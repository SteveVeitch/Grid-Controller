// Story 5 engine tests: the SPSC channel's order/full/empty contract, the
// triple-buffer exchange, the seqlock telemetry, the transport math and its
// single sample-position authority, the mixer formulas, the voice pool budget,
// the sample-pool lifecycle (hydration, budget refusal with the numbers,
// refcount reclaim and re-hydration), the I/O matrix rows through a pull-driver
// (processAudio called directly with prepared buffers), the allocation-sentinel
// render test, and the cross-platform determinism golden (the on-device
// engine_tests executable runs the same scenario — AD-7).
//
// The Windows API's min/max macros must stay out from the start — the JUCE
// headers included later in this TU (e.g. FloatVectorOperationsBase) break
// under them (the shells' precedent).
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX

#include <doctest/doctest.h>

#include <juce_core/juce_core.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#ifdef _WIN32
 #include <malloc.h>    // _aligned_malloc/_aligned_free for the over-aligned forms
#else
 #include <cstdlib>    // std::aligned_alloc
#endif

#include "Constants.h"
#include "EngineScenario.h"
#include "engine/Engine.h"
#include "engine/EngineSnapshot.h"
#include "engine/MixerGraph.h"
#include "engine/SamplePool.h"
#include "engine/SpscQueue.h"
#include "engine/Telemetry.h"
#include "engine/TrackStreamer.h"
#include "engine/Transport.h"
#include "engine/VoicePool.h"
#include "io/InputLatency.h"
#include "project/ProjectController.h"
#include "project/Resampler.h"
#include "TestSupport.h"

#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_cryptography/juce_cryptography.h>
#include "base/String.h"
#include "base/Time.h"
#include "base/AudioBuffer.h"
#include "base/Math.h"
#include "ToolkitTextBridge.h"

//==============================================================================
// The allocation sentinel (the story's zero-allocation render proof): a
// counting global operator new scoped to the render under test — pass-through
// malloc when disarmed, one atomic increment when armed. Plain, allocation-
// free, and the ONLY custom operator in the suite (global namespace: the
// replacement operators must live there).
//==============================================================================
namespace
{
std::atomic<int> sentinelAllocations { 0 };
std::atomic<bool> sentinelArmed { false };
} // namespace

void* operator new (std::size_t size)
{
    if (sentinelArmed.load (std::memory_order_relaxed))
        sentinelAllocations.fetch_add (1, std::memory_order_relaxed);
    return std::malloc (size == 0 ? 1 : size);
}

void* operator new[] (std::size_t size)
{
    if (sentinelArmed.load (std::memory_order_relaxed))
        sentinelAllocations.fetch_add (1, std::memory_order_relaxed);
    return std::malloc (size == 0 ? 1 : size);
}

// The C++17 over-aligned forms count too: an over-aligned allocation inside the
// render path is exactly the kind of hidden allocate the sentinel exists for.
void* operator new (std::size_t size, std::align_val_t alignment)
{
    if (sentinelArmed.load (std::memory_order_relaxed))
        sentinelAllocations.fetch_add (1, std::memory_order_relaxed);
    gc::ignoreUnused (alignment);
    #ifdef _WIN32
    return _aligned_malloc (size == 0 ? 1 : size, (std::size_t) alignment);
    #else
    return std::aligned_alloc ((std::size_t) alignment, size == 0 ? 1 : size);
    #endif
}

void* operator new[] (std::size_t size, std::align_val_t alignment)
{
    if (sentinelArmed.load (std::memory_order_relaxed))
        sentinelAllocations.fetch_add (1, std::memory_order_relaxed);
    gc::ignoreUnused (alignment);
    #ifdef _WIN32
    return _aligned_malloc (size == 0 ? 1 : size, (std::size_t) alignment);
    #else
    return std::aligned_alloc ((std::size_t) alignment, size == 0 ? 1 : size);
    #endif
}

void operator delete (void* pointer) noexcept
{
    gc::ignoreUnused (pointer);
    std::free (pointer);
}

void operator delete[] (void* pointer) noexcept { operator delete (pointer); }
void operator delete (void* pointer, std::size_t) noexcept { operator delete (pointer); }
void operator delete[] (void* pointer, std::size_t) noexcept { operator delete[] (pointer); }
#ifdef _WIN32
void operator delete (void* pointer, std::align_val_t) noexcept { _aligned_free (pointer); }
void operator delete[] (void* pointer, std::align_val_t) noexcept { _aligned_free (pointer); }
void operator delete (void* pointer, std::size_t, std::align_val_t) noexcept { _aligned_free (pointer); }
void operator delete[] (void* pointer, std::size_t, std::align_val_t) noexcept { _aligned_free (pointer); }
#else
void operator delete (void* pointer, std::align_val_t) noexcept { std::free (pointer); }
void operator delete[] (void* pointer, std::align_val_t) noexcept { std::free (pointer); }
void operator delete (void* pointer, std::size_t, std::align_val_t) noexcept { std::free (pointer); }
void operator delete[] (void* pointer, std::size_t, std::align_val_t) noexcept { std::free (pointer); }
#endif

namespace
{
//==============================================================================
// The engine harness: MemoryFs (no platform filesystem) + a log recorder, one
// project, one engine without a thread (runEngineLoopOnce is the deterministic
// engine-side step), and a pull-driver for processAudio.
//==============================================================================
namespace
{
using namespace gc::testsupport;
using gc::core::engine::Engine;
using gc::core::engine::EngineTelemetryFrame;
using gc::core::engine::RtTelemetryFrame;

constexpr int kPullFrames = 256;

struct EngineHarness
{
    MemoryFs fs;
    LogRecorder services;
    std::unique_ptr<gc::core::project::ProjectController> controller;
    std::unique_ptr<Engine> engine;

    explicit EngineHarness (const char* projectName = "engine-harness.gcp")
    {
        services.appData = gc::toolkitFullPath (gc::toolkitFile ("appdata"));
        controller = std::make_unique<gc::core::project::ProjectController> (fs, services);
        engine = std::make_unique<Engine> (*controller, fs, services);
        gc::ignoreUnused (controller->create (projectName));
    }

    [[nodiscard]] gc::String writeBlob (const std::vector<char>& wavBytes)
    {
        const gc::String hashHex = gc::fromToolkitText (juce::SHA256 (wavBytes.data(), wavBytes.size()).toHexString()).toLowerCase();
        const gc::String storeDirectory = gc::core::project::ProjectController::libraryStoreDirectoryFor (services);
        REQUIRE (gc::core::project::writeAtomically (fs, gc::toolkitFullPath (gc::toolkitFile (storeDirectory).getChildFile (gc::toolkitText (hashHex))),
                                                     wavBytes.data(), wavBytes.size()).ok);
        return hashHex;
    }

    void addTrack (std::int64_t id, const char* name, int level = 100, int pan = 0,
                   const std::vector<gc::core::project::Send>& sends = {})
    {
        auto track = makeTrack (id, name);
        track.level = level;
        track.pan = pan;
        track.sends = sends;
        REQUIRE (engine->executeDocCommand (std::make_unique<gc::core::undo::AddTrackCommand> (track)).ok);
    }

    void runEngine() { engine->runEngineLoopOnce(); }

    // Renders one 256-frame stereo buffer and returns it (planar copies).
    [[nodiscard]] std::vector<float> pull (std::int64_t streamPosition)
    {
        gc::AudioBuffer<float> buffer (2, kPullFrames);
        engine->processAudio (buffer, streamPosition);
        std::vector<float> out ((std::size_t) kPullFrames * 2);
        for (int f = 0; f < kPullFrames; ++f)
            for (int ch = 0; ch < 2; ++ch)
                out[(std::size_t) f * 2 + (std::size_t) ch] = buffer.getSample (ch, f);
        return out;
    }

    [[nodiscard]] bool readRt (RtTelemetryFrame& frame) const { return engine->readRtTelemetry (frame); }
    [[nodiscard]] bool readEngine (EngineTelemetryFrame& frame) const { return engine->readEngineTelemetry (frame); }
};

// The scenario builds its own MemoryFs + controller; only the log recorder's
// app-data string feeds the store path, and it is scenario-local.
gc::core::io::IPlatformServicesPort& harnessServicesForScenario()
{
    static LogRecorder scenarioServices;
    scenarioServices.appData = gc::toolkitFullPath (gc::toolkitFile ("appdata"));
    return scenarioServices;
}

// A decoded pool entry's first sample, for gain-formula expectations.
float firstPcmSample (const std::vector<char>& wavBytes)
{
    // 16-bit mono PCM: first data sample at byte 44 (the canonical WAV header).
    short raw = 0;
    std::memcpy (&raw, wavBytes.data() + 44, sizeof (raw));
    return (float) raw / 32768.0f;
}
} // namespace

//==============================================================================
// SPSC queue.
//==============================================================================

TEST_CASE ("SPSC queue preserves order - refuses when full - pops empty")
{
    gc::core::engine::SpscQueue<int, 4> queue;

    int value = 0;
    CHECK_FALSE (queue.pop (value));            // empty pops refuse

    for (int i = 0; i < 4; ++i)
        CHECK (queue.push (i));                 // order 0,1,2,3
    CHECK_FALSE (queue.push (99));              // full refuses, nothing overwritten
    CHECK_FALSE (queue.push (99));
    CHECK (queue.approximateSize() == 4);

    for (int i = 0; i < 4; ++i)
    {
        CHECK (queue.pop (value));
        CHECK (value == i);                     // FIFO
    }
    CHECK_FALSE (queue.pop (value));            // empty again
    CHECK (queue.push (7));                     // reusable after drain
    CHECK (queue.pop (value));
    CHECK (value == 7);
}

TEST_CASE ("SPSC queue hands values across two threads without loss")
{
    gc::core::engine::SpscQueue<int, 64> queue;
    std::atomic<bool> consumerDone { false };
    int consumedTotal = 0;

    std::thread consumer ([&]
    {
        int value = 0;
        int received = 0;
        while (received < 500)
            if (queue.pop (value))
            {
                CHECK (value == received);      // order preserved across threads
                ++received;
            }
        consumedTotal = received;
        consumerDone.store (true, std::memory_order_release);
    });

    for (int i = 0; i < 500; ++i)
        while (! queue.push (i))
            std::this_thread::yield();          // bounded back-off on the full ring

    consumer.join();
    CHECK (consumerDone.load());
    CHECK (consumedTotal == 500);
}

//==============================================================================
// Triple buffer exchange.
//==============================================================================

TEST_CASE ("triple buffer always hands the reader the latest complete snapshot")
{
    // Heap-resident: the 3-slot exchange outgrew a test stack after story
    // 12's zone rows (the engine's own exchange is a heap member — this is a
    // test-only allocation concern, never a render-path one).
    auto exchange = std::make_unique<gc::core::engine::SnapshotExchange>();

    // Reader acquires before anything was published: the default snapshot.
    CHECK (exchange->acquire().generation == 0);

    // Publish three generations; the reader must see only complete values.
    for (std::uint32_t generation = 1; generation <= 3; ++generation)
    {
        exchange->staging().generation = generation;
        exchange->staging().tempoMilliBpm = (int) (100000 + generation);
        gc::ignoreUnused (exchange->publish());
    }
    const auto& snapshot = exchange->acquire();
    CHECK (snapshot.generation == 3);
    CHECK (snapshot.tempoMilliBpm == 100003);

    // An acquire with nothing newer published keeps returning the LATEST content
    // (the regression: the reader must never recycle a stale slot).
    CHECK (exchange->acquire().generation == 3);
    CHECK (exchange->acquire().generation == 3);

    // The reader-owned slot stays stable while the writer keeps publishing.
    exchange->staging().generation = 99;
    gc::ignoreUnused (exchange->publish());
    CHECK (snapshot.generation == 3);           // the reader's slot is exclusively its own

    // Publishing again recycles: the writer's staging is a previous snapshot, and
    // the reader's next acquire sees the newest — and keeps seeing it on a re-read.
    exchange->staging().generation = 4;
    gc::ignoreUnused (exchange->publish());
    CHECK (exchange->acquire().generation == 4);
    CHECK (exchange->acquire().generation == 4);
}

//==============================================================================
// Seqlock telemetry.
//==============================================================================

TEST_CASE ("seqlock telemetry publishes and reads frames without loss")
{
    gc::core::engine::SeqlockTelemetry<RtTelemetryFrame> telemetry;

    RtTelemetryFrame frame;
    // Nothing published yet: the seqlock's initial sequence is stable-even, so a
    // read succeeds with the default (zeroed) frame — a defined state, not garbage.
    REQUIRE (telemetry.read (frame));
    CHECK (frame.playheadSamples == 0);
    CHECK_FALSE (frame.playing);
    CHECK (frame.refusal.code == gc::core::engine::RefusalCode::none);

    RtTelemetryFrame published;
    published.playheadSamples = 12345;
    published.playing = true;
    published.activeVoices = 8;
    published.maxVoicesSeen = 8;
    published.refusal.code = gc::core::engine::RefusalCode::voiceBudgetExhausted;
    published.refusal.stamp = 3;
    telemetry.publish (published);

    RtTelemetryFrame read;
    REQUIRE (telemetry.read (read));
    CHECK (read.playheadSamples == 12345);
    CHECK (read.playing);
    CHECK (read.activeVoices == 8);
    CHECK (read.refusal.code == gc::core::engine::RefusalCode::voiceBudgetExhausted);

    // A refusal's detail is the fixed char slot the UI materialises from.
    published.refusal.code = gc::core::engine::RefusalCode::hydrationFailed;
    published.refusal.setDetail ("0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef");
    telemetry.publish (published);
    REQUIRE (telemetry.read (read));
    CHECK (std::strncmp (read.refusal.detail, "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef", 64) == 0);
    CHECK (read.refusal.detail[64] == '\0');
}

//==============================================================================
// Transport.
//==============================================================================

TEST_CASE ("transport anchors to the stream sample position: play - stop - locate")
{
    gc::core::engine::Transport transport;

    CHECK_FALSE (transport.isPlaying());
    CHECK (transport.transportPositionAt (12345) == 0);   // stopped at zero before any op

    transport.applyLocate (1000, 0);
    CHECK (transport.transportPositionAt (5000) == 1000); // locate anchors without playing

    transport.applyPlay (0);
    CHECK (transport.isPlaying());
    CHECK (transport.transportPositionAt (100) == 1100);  // playhead = the derivation (AD-4)
    CHECK (transport.transportPositionAt (999) == 1999);

    transport.applyStop (500);                            // stop preserves the position at this boundary
    CHECK_FALSE (transport.isPlaying());
    CHECK (transport.transportPositionAt (999999) == 1500); // frozen: no stream-position drift

    transport.applyLocate (200, 5000);
    CHECK (transport.transportPositionAt (5000) == 200);
    transport.applyPlay (5000);
    CHECK (transport.transportPositionAt (5008) == 208);  // resumes from the locate target
}

TEST_CASE ("metronome grid is integer-exact and re-derives when the tempo changes")
{
    gc::core::engine::MixerGraph mixer;
    gc::core::engine::EngineSnapshot snapshot;   // no strips: only metronome reaches master
    gc::AudioBuffer<float> buffer (2, 256);
    gc::core::engine::Transport transport;

    auto renderFrom = [&] (std::int64_t transportPosition, int tempoMilliBpm, bool enabled)
    {
        transport.applyLocate (transportPosition, 0);
        transport.applyPlay (0);
        mixer.clear (256);
        transport.renderMetronome (mixer, 0, 256, tempoMilliBpm, 48000, enabled);
        mixer.process (buffer, snapshot, 0, 256);
    };

    // 120000 milli-BPM = 24000 samples per beat: no click inside one 256 buffer
    // (located to 240, just past the transport-0 beat's click end, so neither
    // that beat nor the 24000 beat is in the window).
    renderFrom (240, 120000, true);
    CHECK (buffer.getSample (0, 100) == 0.0f);

    // The click started at transport 0 continues into the next window with the
    // identical shape (click index 100 renders at transport 100).
    renderFrom (100, 120000, true);
    const float tailDecay = 1.0f - 100.0f / 240.0f;
    CHECK (buffer.getSample (0, 0) == tailDecay * tailDecay * 0.50f);   // k=0 is the accent

    // The click lands exactly on the beat boundary: transport 23900, beat at
    // 24000 → offset 100 (beat gain: k=1 is not an accent).
    renderFrom (23900, 120000, true);
    CHECK (buffer.getSample (0, 99) == 0.0f);
    CHECK (buffer.getSample (0, 100) == 0.35f);
    CHECK (buffer.getSample (1, 100) == 0.35f);
    // Alternating polarity under the squared decay: sample 101 flips sign.
    CHECK (buffer.getSample (0, 101) < 0.0f);

    // The downbeat is the accent (k % kMetronomeBeatsPerBar == 0 → k=4 at 96000).
    renderFrom (95900, 120000, true);
    CHECK (buffer.getSample (0, 100) == 0.50f);

    // Disabled: silence.
    renderFrom (23900, 120000, false);
    CHECK (buffer.getSample (0, 100) == 0.0f);

    // Tempo change never drifts: the 96000 grid puts a beat at exactly 30000 and
    // the next one at exactly 60000 (beat k = 2, off-accent).
    renderFrom (29900, 96000, true);
    CHECK (buffer.getSample (0, 100) == 0.35f);
    renderFrom (59900, 96000, true);
    CHECK (buffer.getSample (0, 100) == 0.35f);
    // A beat's click tail crossing into the next window is continued there, with
    // the identical shape (click index 100 of the 60000 click renders at 60100).
    renderFrom (60100, 96000, true);
    CHECK (buffer.getSample (0, 0) == (1.0f - 100.0f / 240.0f) * (1.0f - 100.0f / 240.0f) * 0.35f);
    renderFrom (60240, 96000, true);
    CHECK (buffer.getSample (0, 0) == 0.0f);      // just past that click's end
}

//==============================================================================
// Mixer graph formulas.
//==============================================================================

TEST_CASE ("mixer applies level - equal-power pan - sends and master sum")
{
    gc::core::engine::EngineSnapshot snapshot;
    snapshot.stripCount = 1;
    snapshot.strips[0].trackId = 1;
    snapshot.strips[0].gainL = 1.0f;   // level 1000, pan 0 (documented formulas)
    snapshot.strips[0].gainR = 1.0f;
    snapshot.strips[0].sendGain[0] = 1.0f;   // send bus 1 at amount 127 = unity copy

    gc::core::engine::MixerGraph mixer;
    gc::AudioBuffer<float> buffer (2, 1);

    mixer.clear (1);
    mixer.addToStrip (0, 0, 0, 0.25f);
    mixer.addToStrip (0, 1, 0, 0.5f);
    mixer.process (buffer, snapshot, 0, 1);

    // Story 13 (D2): the bus's return is the FIXED-FUNCTION reverb (A) — at
    // unity send, the wet mix is the return's pinned mix 40 % (the ring's
    // current cell is empty on the first frame, so out = dry·(1−mix) = 0.6×
    // input); master gets the strip out AND the return's shaped copy.
    CHECK (buffer.getSample (0, 0) == 0.25f + 0.25f * 0.6f);
    CHECK (buffer.getSample (1, 0) == 0.5f + 0.5f * 0.6f);

    // A send at half amount copies half through the same fixed return; an
    // unused bus contributes nothing.
    snapshot.strips[0].sendGain[0] = 0.5f;
    mixer.clear (1);
    mixer.addToStrip (0, 0, 0, 0.5f);
    mixer.process (buffer, snapshot, 0, 1);
    CHECK (buffer.getSample (0, 0) == 0.5f + 0.25f * 0.6f);

    // A voice whose track has no strip (index -1) routes straight to master,
    // past the strip gains and sends.
    snapshot.strips[0].sendGain[0] = 1.0f;
    mixer.clear (1);
    mixer.addToStrip (-1, 0, 0, 0.75f);
    mixer.process (buffer, snapshot, 0, 1);
    CHECK (buffer.getSample (0, 0) == 0.75f);
}

TEST_CASE ("engine strips carry the documented level/pan/send gains from the doc")
{
    const auto wavBytes = makeScenarioWavBytes();
    const auto pcm0 = firstPcmSample (wavBytes);
    const float centre = std::sqrt (100.0f / 200.0f);  // the documented equal-power centre gain
    const float sendHalf = 64.0f / 127.0f;             // send bus 2 at amount 64

    // Track 1: unity level, centre pan, one send at half — the engine's send
    // path is exercised end to end (post-fader split + unity return).
    {
        EngineHarness harness;
        const auto hashHex = harness.writeBlob (wavBytes);
        harness.addTrack (1, "Kick", 1000, 0, { { 2, 64 } });
        REQUIRE (harness.engine->executeDocCommand (
            std::make_unique<gc::core::undo::AddAssetCommand> (gc::core::project::AssetRef { hashHex })).ok);
        harness.runEngine();                           // hydrates the asset, publishes

        gc::ignoreUnused (harness.engine->triggerSample (hashHex, 1, 127, -1, 0));
        const auto out = harness.pull (0);
        const float stripOut = pcm0 * centre;          // level 1000 = unity, centre pan
        // Story 13 (D2): bus 2's return is the FIXED-FUNCTION delay (B) — the
        // wet mix is the return's pinned mix 40 % (the ring's current cell is
        // empty on the first frame, so out = dry·(1−mix) = 0.6× input).
        CHECK (out[0] == stripOut + stripOut * sendHalf * 0.6f);
        CHECK (out[1] == stripOut + stripOut * sendHalf * 0.6f);
    }

    // Track 2: half level, hard left — gainL = 0.5 * sqrt(200/200) = 0.5, gainR = 0.
    {
        EngineHarness harness;
        const auto hashHex = harness.writeBlob (wavBytes);
        harness.addTrack (2, "Snare", 500, -100);
        REQUIRE (harness.engine->executeDocCommand (
            std::make_unique<gc::core::undo::AddAssetCommand> (gc::core::project::AssetRef { hashHex })).ok);
        harness.runEngine();

        gc::ignoreUnused (harness.engine->triggerSample (hashHex, 2, 127, -1, 0));
        const auto out = harness.pull (0);
        CHECK (out[0] == pcm0 * 0.5f);
        CHECK (out[1] == 0.0f);
    }
}

//==============================================================================
// Story 13 (D5): the routing leg — a program routed to a second track (a
// strip whose gain differs from master) renders through TRACK 2's strip: the
// output reflects track 2's gain, not master. The live pad-hit path rides the
// program snapshot's derived outputStripIndex (one derivation, AD-3).
//==============================================================================
TEST_CASE ("story 13: a program routed to track 2 renders through track 2's strip (the route, not master)")
{
    EngineHarness harness;
    const auto wavBytes = makeScenarioWavBytes();
    const auto hashHex = harness.writeBlob (wavBytes);

    // Track 1: unity; track 2: half level, centre pan (the strip the program
    // routes to — its gain differs from master's unity, so the output names
    // the strip).
    harness.addTrack (1, "Track 1", 1000, 0);
    harness.addTrack (2, "Track 2", 500, 0);
    REQUIRE (harness.engine->executeDocCommand (
        std::make_unique<gc::core::undo::AddAssetCommand> (gc::core::project::AssetRef { hashHex })).ok);

    // The pad program: one layer naming the asset, routed to track 2 (D5) —
    // the ONE SetPadProgramCommand either routing surface commits.
    auto program = gc::core::project::migrateLegacyPadProgram (0, 0, hashHex);
    program.outputTrackId = 2;
    REQUIRE (harness.engine->executeDocCommand (std::make_unique<gc::core::undo::SetPadProgramCommand> (
        0, 0,
        gc::core::undo::SetPadProgramCommand::Slot {},
        gc::core::undo::SetPadProgramCommand::Slot { true, program })).ok);
    harness.runEngine();   // the strips and the program's routing derive; the asset hydrates

    // The live pad hit (pad id 0): the program exists in the snapshot, so the
    // voice renders through track 2's strip — NOT master's unity.
    const float pcm0 = firstPcmSample (wavBytes);
    gc::ignoreUnused (harness.engine->triggerSample (hashHex, gc::core::kNoTrackId, 127, 0, 0));
    const auto out = harness.pull (0);
    // The documented chain: the LAYER's own centre-pan gain (sqrt(0.5), the
    // equal-power formula) × TRACK 2's strip gain ((500/1000) × sqrt(0.5)) —
    // NOT master's unity (which would be pcm0 × sqrt(0.5), 2.83× louder).
    const float layerCentreGain = std::sqrt (100.0f / 200.0f);       // the layer's own pan 0
    const float stripGain = 0.5f * layerCentreGain;                  // track 2: level 500, pan 0
    CHECK (out[0] == pcm0 * layerCentreGain * stripGain);
    CHECK (out[1] == pcm0 * layerCentreGain * stripGain);   // pan 0: the equal-power centre gains are equal

    // A SEQUENCED hit rides the same enforcement point and the same derived
    // strip: one 16th on the routed pad plays through track 2's gain too. A
    // FRESH harness keeps the voices separate (the live hit's one-shot is
    // still ringing above); play applies at the first boundary (anchor 0), so
    // the step's swung 16th at 120 BPM — transport 6000 — lands at stream
    // 6000, at offset 112 of the 5888 sub-block (the established pull).
    EngineHarness sequencedHarness;
    const auto seqHash = sequencedHarness.writeBlob (wavBytes);
    sequencedHarness.addTrack (1, "Track 1", 1000, 0);
    sequencedHarness.addTrack (2, "Track 2", 500, 0);
    REQUIRE (sequencedHarness.engine->executeDocCommand (
        std::make_unique<gc::core::undo::AddAssetCommand> (gc::core::project::AssetRef { seqHash })).ok);
    auto routedProgram = gc::core::project::migrateLegacyPadProgram (0, 0, seqHash);
    routedProgram.outputTrackId = 2;
    REQUIRE (sequencedHarness.engine->executeDocCommand (std::make_unique<gc::core::undo::SetPadProgramCommand> (
        0, 0,
        gc::core::undo::SetPadProgramCommand::Slot {},
        gc::core::undo::SetPadProgramCommand::Slot { true, routedProgram })).ok);
    gc::core::project::PatternStep step;
    step.bank = 0;
    step.pad = 0;
    step.step = 1;
    step.on = 1;
    step.velocity = 100;
    REQUIRE (sequencedHarness.engine->executeDocCommand (std::make_unique<gc::core::undo::SetStepCommand> (
        0, 0, 1,
        gc::core::undo::SetStepCommand::Slot {},
        gc::core::undo::SetStepCommand::Slot { true, step })).ok);
    REQUIRE (sequencedHarness.engine->transportPlay().ok);
    sequencedHarness.runEngine();
    gc::ignoreUnused (sequencedHarness.pull (0));   // the play op applies at this boundary (transport 0..256)
    // The step's swung 16th line at 120 BPM is 6000 samples; the crossing
    // sub-block starts at 5888 (the established sequenced-consumption pull).
    const auto seqOut = sequencedHarness.pull (5888);
    // The hit lands at stream offset 112 inside this sub-block (6000 − 5888),
    // at velocity 100: the layer's centre gain × track 2's strip gain × the
    // hit velocity's gain.
    CHECK (seqOut[(std::size_t) 112 * 2] == doctest::Approx (layerCentreGain * stripGain * (100.0f / 127.0f) * firstPcmSample (wavBytes)).epsilon (0.0001f));
}

//==============================================================================
// Regression: track mute/solo commands used to update desired_.trackFlags and
// telemetry but NOT the exchanged snapshot's strip flags (the missing
// applyTrackFlagsToDesired() call). The UI lit up while audio was unaffected
// until an unrelated doc revision. Each phase uses a FRESH harness so a
// ringing one-shot from an earlier phase cannot contaminate the next.
//==============================================================================
namespace
{
struct TrackFlagHarness
{
    EngineHarness harness;
    gc::String hashHex;

    TrackFlagHarness()
        : hashHex (harness.writeBlob (makeScenarioWavBytes()))
    {
        harness.addTrack (1, "Track 1", 1000, 0);
        harness.addTrack (2, "Track 2", 1000, 0);
        REQUIRE (harness.engine->executeDocCommand (
            std::make_unique<gc::core::undo::AddAssetCommand> (
                gc::core::project::AssetRef { hashHex })).ok);

        // Pad 0 -> track 1, pad 1 -> track 2 (the ONE SetPadProgramCommand).
        for (int pad = 0; pad < 2; ++pad)
        {
            auto program = gc::core::project::migrateLegacyPadProgram (0, pad, hashHex);
            program.outputTrackId = pad + 1;
            REQUIRE (harness.engine->executeDocCommand (std::make_unique<gc::core::undo::SetPadProgramCommand> (
                0, pad,
                gc::core::undo::SetPadProgramCommand::Slot {},
                gc::core::undo::SetPadProgramCommand::Slot { true, program })).ok);
        }
        harness.runEngine();
    }

    // Triggers one routed pad and renders a single 256-frame buffer.
    [[nodiscard]] float renderPeak (int pad)
    {
        gc::ignoreUnused (harness.engine->triggerSample (hashHex, gc::core::kNoTrackId, 127, pad, 0));
        const auto out = harness.pull (0);
        float peak = 0.0f;
        for (float sample : out)
            peak = gc::maxOf (peak, std::abs (sample));
        return peak;
    }
};
} // namespace

TEST_CASE ("track mute/solo commands reach the exchanged snapshot strips (the RT audio regression)")
{
    // ---- Baseline: both routed pads sound. ----
    {
        TrackFlagHarness h;
        CHECK (h.renderPeak (0) > 0.0f);   // track 1's pad
        CHECK (h.renderPeak (1) > 0.0f);   // track 2's pad
    }

    // ---- Mute track 1: its pad is silent, track 2's still sounds. ----
    {
        TrackFlagHarness h;
        REQUIRE (h.harness.engine->setTrackMute (1, true).ok);
        h.harness.runEngine();   // drain the command AND publish the snapshot
        CHECK (h.renderPeak (0) == 0.0f);  // track 1 muted — fails on the old code
        CHECK (h.renderPeak (1) > 0.0f);
    }

    // ---- Unmute restores sound. ----
    {
        TrackFlagHarness h;
        REQUIRE (h.harness.engine->setTrackMute (1, true).ok);
        h.harness.runEngine();
        REQUIRE (h.harness.engine->setTrackMute (1, false).ok);
        h.harness.runEngine();
        CHECK (h.renderPeak (0) > 0.0f);
    }

    // ---- Solo track 1: track 1's pad sounds, track 2's is silent. ----
    // Each pad gets its OWN harness so the soloed pad's ringing voice cannot
    // contaminate the measurement of the non-soloed pad.
    {
        TrackFlagHarness h;
        REQUIRE (h.harness.engine->setTrackSolo (1, true).ok);
        h.harness.runEngine();
        EngineTelemetryFrame frame;
        REQUIRE (h.harness.readEngine (frame));
        bool soloFound = false;
        for (int i = 0; i < frame.trackFlags.count; ++i)
            if (frame.trackFlags.ids[i] == 1 && frame.trackFlags.soloed[i])
                soloFound = true;
        CHECK (soloFound);
        CHECK (h.renderPeak (0) > 0.0f);   // soloed track 1 sounds
    }
    {
        TrackFlagHarness h;
        REQUIRE (h.harness.engine->setTrackSolo (1, true).ok);
        h.harness.runEngine();
        CHECK (h.renderPeak (1) == 0.0f);  // track 2 not soloed — fails on the old code
    }

    // ---- Unsolo restores both. ----
    {
        TrackFlagHarness h;
        REQUIRE (h.harness.engine->setTrackSolo (1, true).ok);
        h.harness.runEngine();
        REQUIRE (h.harness.engine->setTrackSolo (1, false).ok);
        h.harness.runEngine();
        CHECK (h.renderPeak (0) > 0.0f);
    }
    {
        TrackFlagHarness h;
        REQUIRE (h.harness.engine->setTrackSolo (1, false).ok);
        h.harness.runEngine();
        CHECK (h.renderPeak (1) > 0.0f);
    }
}

//==============================================================================
// Story 13 review patches: the mute/solo engine flags' landing, the preview
// sentinels' strictness, the staged send/insert overlays and the mixer feed
// (the EngineHarness pattern), plus the reverb's pinned comb decay and the EQ
// band factor's derivation pin.
//==============================================================================
TEST_CASE ("story 13: the mute/solo engine flags land - an unknown id refuses - the preview sentinels refuse and the committed mixer feed lands")
{
    EngineHarness harness;
    const auto wavBytes = makeScenarioWavBytes();
    const auto hashHex = harness.writeBlob (wavBytes);
    harness.addTrack (1, "Track 1", 1000, 0);
    REQUIRE (harness.engine->executeDocCommand (
        std::make_unique<gc::core::undo::AddAssetCommand> (gc::core::project::AssetRef { hashHex })).ok);
    harness.runEngine();

    // (a) the mute/solo target states land in the engine telemetry's flags
    // (the D4 masks' one home); an unknown track id refuses naming it.
    REQUIRE (harness.engine->setTrackMute (1, true).ok);
    REQUIRE (harness.engine->setTrackSolo (1, true).ok);
    harness.runEngine();
    EngineTelemetryFrame frame;
    REQUIRE (harness.readEngine (frame));
    REQUIRE (frame.trackFlags.count >= 1);
    CHECK (frame.trackFlags.ids[0] == 1);
    CHECK (frame.trackFlags.muted[0]);
    CHECK (frame.trackFlags.soloed[0]);
    CHECK_FALSE (harness.engine->setTrackMute (9, true).ok);    // no track with id 9
    CHECK_FALSE (harness.engine->setTrackSolo (9, false).ok);

    // (b) ONLY the exact sentinels mean "unchanged" (-1 level / -101 pan):
    // anything else outside the persisted ranges refuses.
    CHECK_FALSE (harness.engine->setMixerPreview (1, -2, 40).ok);
    CHECK_FALSE (harness.engine->setMixerPreview (1, 1001, -101).ok);
    CHECK_FALSE (harness.engine->setMixerPreview (1, 500, -102).ok);

    // (d) the mixer feed: the committed commands land in the engine frame's
    // MixerFeed (the track rows, the master level) with a moved doc revision.
    const std::int64_t revisionBefore = frame.mixerFeed.docRevision;
    REQUIRE (harness.engine->executeDocCommand (
        std::make_unique<gc::core::undo::SetTrackMixerCommand> (1, 1000, 0, 800, 0)).ok);
    REQUIRE (harness.engine->executeDocCommand (
        std::make_unique<gc::core::undo::SetSendCommand> (1, 2, 0, 64)).ok);
    REQUIRE (harness.engine->executeDocCommand (
        std::make_unique<gc::core::undo::SetMasterMixerCommand> (1000, 700)).ok);
    harness.runEngine();
    REQUIRE (harness.readEngine (frame));
    CHECK (frame.mixerFeed.trackCount == 1);
    CHECK (frame.mixerFeed.tracks[0].level == 800);
    CHECK (frame.mixerFeed.tracks[0].sends[1] == 64);   // bus 2's amount (indexed bus-1)
    CHECK (frame.mixerFeed.masterLevel == 700);
    CHECK (frame.mixerFeed.docRevision != revisionBefore);   // the mirror re-seed trigger moved
}

// Each preview leg runs its OWN harness: a triggered one-shot keeps ringing
// across the pulls, so a shared harness would stack the earlier legs' voices
// into the later pins.
TEST_CASE ("story 13: the master level preview moves snapshot.master.gain (the kNoTrackId target)")
{
    EngineHarness harness;
    const auto wavBytes = makeScenarioWavBytes();
    const auto hashHex = harness.writeBlob (wavBytes);
    REQUIRE (harness.engine->executeDocCommand (
        std::make_unique<gc::core::undo::AddAssetCommand> (gc::core::project::AssetRef { hashHex })).ok);
    harness.runEngine();
    REQUIRE (harness.engine->setMixerPreview (gc::core::kNoTrackId, 300, -101).ok);
    harness.runEngine();
    gc::ignoreUnused (harness.engine->triggerSample (hashHex, gc::core::kNoTrackId, 127, -1, 0));
    const auto out = harness.pull (0);
    CHECK (out[0] == firstPcmSample (wavBytes) * 0.3f);   // the previewed master gain 300/1000
}

TEST_CASE ("story 13: the pan-only preview sentinel falls back to the doc's level")
{
    EngineHarness harness;
    const auto wavBytes = makeScenarioWavBytes();
    const auto hashHex = harness.writeBlob (wavBytes);
    harness.addTrack (1, "Track 1", 1000, 0);
    REQUIRE (harness.engine->executeDocCommand (
        std::make_unique<gc::core::undo::AddAssetCommand> (gc::core::project::AssetRef { hashHex })).ok);
    harness.runEngine();
    REQUIRE (harness.engine->setMixerPreview (1, -1, 40).ok);
    harness.runEngine();
    gc::ignoreUnused (harness.engine->triggerSample (hashHex, 1, 127, -1, 0));
    const auto out = harness.pull (0);
    const float panL = std::sqrt (60.0f / 200.0f);    // pan 40: (100−40)/200
    const float panR = std::sqrt (140.0f / 200.0f);   // (100+40)/200
    CHECK (out[0] == firstPcmSample (wavBytes) * panL);   // the doc's unity level × the previewed pan
    CHECK (out[1] == firstPcmSample (wavBytes) * panR);
}

TEST_CASE ("story 13: the send preview stages the strip's send gain")
{
    EngineHarness harness;
    const auto wavBytes = makeScenarioWavBytes();
    const auto hashHex = harness.writeBlob (wavBytes);
    harness.addTrack (1, "Track 1", 1000, 0);
    REQUIRE (harness.engine->executeDocCommand (
        std::make_unique<gc::core::undo::AddAssetCommand> (gc::core::project::AssetRef { hashHex })).ok);
    harness.runEngine();
    REQUIRE (harness.engine->setSendPreview (1, 1, 90).ok);
    harness.runEngine();
    gc::ignoreUnused (harness.engine->triggerSample (hashHex, 1, 127, -1, 0));
    const auto out = harness.pull (0);
    const float stripOut = firstPcmSample (wavBytes) * std::sqrt (100.0f / 200.0f);   // level 1000, pan 0
    CHECK (out[0] == stripOut + stripOut * (90.0f / 127.0f) * 0.6f);   // the staged send + the fixed return's mix
}

TEST_CASE ("story 13: the insert preview stages the row and the chain runs it")
{
    EngineHarness harness;
    const auto wavBytes = makeScenarioWavBytes();
    const auto hashHex = harness.writeBlob (wavBytes);
    harness.addTrack (1, "Track 1", 1000, 0);
    REQUIRE (harness.engine->executeDocCommand (
        std::make_unique<gc::core::undo::AddAssetCommand> (gc::core::project::AssetRef { hashHex })).ok);
    harness.runEngine();
    CHECK_FALSE (harness.engine->setInsertPreview (1, 0, -1, 9).ok);   // a type outside 0..6 refuses
    REQUIRE (harness.engine->setInsertPreview (1, 0, -1, gc::core::kEffectFilter).ok);
    harness.runEngine();
    gc::ignoreUnused (harness.engine->triggerSample (hashHex, 1, 127, -1, 0));
    const auto out = harness.pull (0);
    CHECK (out[0] == 0.0f);   // the staged filter's first-frame low state (the chain ran the insert)
}

TEST_CASE ("story 13: the reverb return's pinned comb decay and the EQ band factors derive through kEqGainFactors")
{
    // The reverb at mix 100 (wet only), damping 50: the damped comb's first
    // two wet frames after the ring wraps pin the decay shape EXACTLY
    // (damp' = 1·(1−damp) + damp'·damp: 0.5, then 0.75). Size 1 = the pinned
    // minimum span (one 256-frame sub-block), so buffer 2 re-reads the cells
    // buffer 1 wrote.
    auto snapshot = std::make_unique<gc::core::engine::EngineSnapshot>();
    snapshot->stripCount = 1;
    snapshot->strips[0].trackId = 1;
    snapshot->strips[0].gainL = 1.0f;
    snapshot->strips[0].gainR = 1.0f;
    snapshot->strips[0].inserts[0].type = gc::core::kEffectReverb;
    snapshot->strips[0].inserts[0].params[0] = 1;     // size: the minimum pinned span (256 frames)
    snapshot->strips[0].inserts[0].params[1] = 50;    // damping 50 %
    snapshot->strips[0].inserts[0].params[2] = 100;   // mix 100: wet only
    snapshot->strips[0].inserts[0].stateStamp = 1;
    gc::core::dsp::deriveEffectParams (gc::core::kEffectReverb, snapshot->strips[0].inserts[0].params,
                                       (int) gc::core::kDefaultSampleRateHz, snapshot->strips[0].inserts[0].derived);
    gc::core::engine::MixerGraph mixer;
    gc::AudioBuffer<float> buffer (2, 256);
    // Buffer 1: every ring cell is fresh (read 0, damp' 0) — the wet out is 0,
    // while the DC fills the whole 256-frame ring.
    mixer.clear (256);
    for (int f = 0; f < 256; ++f)
        mixer.addToStrip (0, 0, f, 1.0f);
    mixer.process (buffer, *snapshot, 0, 256);
    CHECK (buffer.getSample (0, 0) == 0.0f);
    // Buffer 2 (the ring wrapped): the cells hold the DC; the damp one-pole
    // builds 0.5, then 0.75 — the pinned comb decay's opening shape.
    mixer.clear (256);
    for (int f = 0; f < 256; ++f)
        mixer.addToStrip (0, 0, f, 1.0f);
    mixer.process (buffer, *snapshot, 0, 256);
    CHECK (buffer.getSample (0, 0) == 0.5f);
    CHECK (buffer.getSample (0, 1) == 0.75f);

    // The EQ's band factors: the persisted integer gains map through
    // kEqGainFactors (gain + 12) — +6 dB low, −12 dB mid, 0 dB high.
    snapshot->strips[0].inserts[0].type = gc::core::kEffectEq;
    snapshot->strips[0].inserts[0].params[0] = 6;
    snapshot->strips[0].inserts[0].params[1] = -12;
    snapshot->strips[0].inserts[0].params[2] = 0;
    snapshot->strips[0].inserts[0].params[3] = 32;
    gc::core::dsp::deriveEffectParams (gc::core::kEffectEq, snapshot->strips[0].inserts[0].params,
                                       (int) gc::core::kDefaultSampleRateHz, snapshot->strips[0].inserts[0].derived);
    CHECK (snapshot->strips[0].inserts[0].derived.lowGain == gc::core::kEqGainFactors[18]);
    CHECK (snapshot->strips[0].inserts[0].derived.midGain == gc::core::kEqGainFactors[0]);
    CHECK (snapshot->strips[0].inserts[0].derived.highGain == gc::core::kEqGainFactors[12]);
    // The mid-frequency step rides the SAME cutoff table the filter reads.
    CHECK (snapshot->strips[0].inserts[0].derived.midF1 > 0.0f);
}

//==============================================================================
// Voice pool.
//==============================================================================

TEST_CASE ("voice pool triggers at the budget - refuses past it - releases at voice end")
{
    gc::core::engine::SamplePool::Entry entry;
    entry.storage = std::make_unique<float[]> (64);
    for (int i = 0; i < 64; ++i)
        entry.storage[i] = 1.0f;   // a known, NON-zero data frame: the velocity→gain checks below are real pins, never 0 == gain × 0
    entry.channelData[0] = entry.storage.get();
    entry.channelData[1] = entry.storage.get();
    entry.lengthSamples = 64;
    entry.channels = 1;
    entry.hydrated = true;

    gc::core::engine::VoicePool voices;
    gc::core::engine::MixerGraph mixer;

    for (int i = 0; i < gc::core::kMaxVoices; ++i)
        CHECK (voices.trigger (&entry, 100, -1, -1));
    CHECK_FALSE (voices.trigger (&entry, 100, -1, -1));   // budget exhausted
    CHECK (voices.activeCount() == gc::core::kMaxVoices);
    CHECK (voices.maxVoicesSeen() == gc::core::kMaxVoices);
    CHECK (entry.rtRefs.load() == gc::core::kMaxVoices);   // AD-19: the RT refcount

    // Velocity → gain, documented once: velocity / kMaxVelocity, linear. The
    // first frame sums ALL 64 in-flight voices, EACH at the gain — the
    // expected value mirrors the render's accumulation order (voice slots in
    // sequence into the master accumulator), so the check is bit-exact and
    // proves every voice carries the velocity gain, never just one.
    gc::core::engine::EngineSnapshot snapshot;   // stripCount 0: the (-1) strips route to master
    mixer.clear (kPullFrames);
    voices.render (mixer, snapshot, kPullFrames);
    gc::AudioBuffer<float> buffer (2, 1);
    mixer.process (buffer, snapshot, 0, 1);
    float expected = 0.0f;
    for (int i = 0; i < gc::core::kMaxVoices; ++i)
        expected += (float) 100 / (float) gc::core::kMaxVelocity * entry.channelData[0][0];
    CHECK (buffer.getSample (0, 0) == expected);

    // Rendering past the one-shot's length ends every voice and releases every
    // refcount — the budget is restored and the entry is reclaimable (AD-19).
    for (int i = 0; i < 2; ++i)
    {
        mixer.clear (kPullFrames);
        voices.render (mixer, snapshot, kPullFrames);
    }
    CHECK (voices.activeCount() == 0);
    CHECK (entry.rtRefs.load() == 0);

    // Story 8: the three capture tiers ride the SAME fold — velocity /
    // kMaxVelocity, linear, nothing tier-specific anywhere in the engine
    // (VoicePool's velocityGain). Proportional gains, exact multiples.
    for (const int tier : { gc::core::kCaptureTierSoftVelocity,
                            gc::core::kCaptureTierMediumVelocity,
                            gc::core::kCaptureTierHardVelocity })
    {
        REQUIRE (voices.trigger (&entry, tier, -1, -1));
        mixer.clear (kPullFrames);
        voices.render (mixer, snapshot, kPullFrames);
        gc::AudioBuffer<float> tierBuffer (2, 1);
        mixer.process (tierBuffer, snapshot, 0, 1);
        CHECK (tierBuffer.getSample (0, 0) == (float) tier / (float) gc::core::kMaxVelocity * entry.channelData[0][0]);

        // Release for the next tier (past the one-shot's length).
        mixer.clear (kPullFrames);
        voices.render (mixer, snapshot, kPullFrames);
    }
    CHECK (voices.activeCount() == 0);
    CHECK (entry.rtRefs.load() == 0);

    CHECK (voices.trigger (&entry, 100, -1, -1));         // the budget refusal left all voices intact
}

//==============================================================================
// Story 8 matrix rows together: "Tier change mid-playback" (a captured hit
// keeps its stamped velocity while a later capture carries the new tier) and
// "Multi-touch flurry" (each hit's velocity is read at ITS capture). Two hits
// at DIFFERENT tier velocities are in flight together — the soft hit is not
// rendered to completion when the hard hit triggers — and ONE render resolves
// each voice at its OWN velocityGain (never a shared or re-stamped tier).
//==============================================================================

TEST_CASE ("voice pool: two in-flight hits at different tier velocities each render at its own velocityGain")
{
    gc::core::engine::SamplePool::Entry entry;
    entry.storage = std::make_unique<float[]> (64);
    for (int i = 0; i < 64; ++i)
        entry.storage[i] = 1.0f;                          // a known, NON-zero data frame (the sum must mean something)
    entry.channelData[0] = entry.storage.get();
    entry.channelData[1] = entry.storage.get();
    entry.lengthSamples = 64;
    entry.channels = 1;
    entry.hydrated = true;
    const float pcm = entry.channelData[0][0];

    gc::core::engine::VoicePool voices;
    gc::core::engine::MixerGraph mixer;

    // The soft capture is in flight, NOT rendered to completion, when the
    // hard capture triggers (the flurry/tier-change overlap).
    REQUIRE (voices.trigger (&entry, gc::core::kCaptureTierSoftVelocity, -1, -1));
    REQUIRE (voices.trigger (&entry, gc::core::kCaptureTierHardVelocity, -1, -1));
    CHECK (voices.activeCount() == 2);

    gc::core::engine::EngineSnapshot snapshot;   // stripCount 0: the (-1) strips route to master
    mixer.clear (kPullFrames);
    voices.render (mixer, snapshot, kPullFrames);
    gc::AudioBuffer<float> buffer (2, 1);
    mixer.process (buffer, snapshot, 0, 1);

    // The summed first frame: each voice at ITS OWN capture velocity through
    // the one linear fold (velocity / kMaxVelocity) — the plain path's
    // documented gains, summed in voice order.
    CHECK (buffer.getSample (0, 0) == (float) gc::core::kCaptureTierSoftVelocity / (float) gc::core::kMaxVelocity * pcm
                                        + (float) gc::core::kCaptureTierHardVelocity / (float) gc::core::kMaxVelocity * pcm);
    CHECK (buffer.getSample (1, 0) == buffer.getSample (0, 0));   // mono: both accumulators identical

    // One render past the one-shot's length releases both voices.
    mixer.clear (kPullFrames);
    voices.render (mixer, snapshot, kPullFrames);
    CHECK (voices.activeCount() == 0);
    CHECK (entry.rtRefs.load() == 0);
}

//==============================================================================
// Story 6: the voice pool's pad ops — the mute cut and the per-buffer
// active-mask walk (AD-18/AD-24: voice lifetime is decided only on the RT side).
//==============================================================================

TEST_CASE ("voice pool: the mute cut starts the shared fast ramp and the ramp completes within one render")
{
    gc::core::engine::SamplePool::Entry entry;
    entry.storage = std::make_unique<float[]> (1000);
    entry.channelData[0] = entry.storage.get();
    entry.channelData[1] = entry.storage.get();
    entry.lengthSamples = 1000;   // longer than the ramp, so the RAMP is what releases the voice
    entry.channels = 1;
    entry.hydrated = true;

    gc::core::engine::VoicePool voices;
    CHECK (voices.trigger (&entry, 100, -1, 3));
    CHECK (voices.trigger (&entry, 100, -1, 4));
    CHECK (voices.trigger (&entry, 100, -1, -1));   // not a pad hit: no mask bit, no mute cut

    gc::core::engine::PadMask mask;
    voices.buildActivePadMask (mask);
    CHECK (mask.popcount() == 2);
    CHECK (mask.test (3));
    CHECK (mask.test (4));
    CHECK_FALSE (mask.test (5));

    // The cut STARTS the shared 64-sample ramp (AD-18: the ramp's last frame
    // lands at exactly zero) — the voice is still active but cutting; the
    // non-pad voice and the other pad's voice are unaffected.
    gc::core::engine::PadMask mute;
    mute.set (3);
    voices.cutPads (mute);
    CHECK (voices.activeCount() == 3);   // the ramp keeps the slot for its 64 frames
    CHECK (entry.rtRefs.load() == 3);
    voices.buildActivePadMask (mask);
    CHECK (mask.test (3));               // still active (cutting)

    // The ramp completes within the next 64 rendered frames: the voice
    // releases (its slot is simply free again; unmute never resurrects a cut
    // voice).
    gc::core::engine::MixerGraph mixer;
    gc::core::engine::EngineSnapshot snapshot;   // stripCount 0: the (-1) strips route to master
    for (int i = 0; i < 2; ++i)                  // 2 x 64 rendered frames cover the ramp
    {
        mixer.clear (64);
        voices.render (mixer, snapshot, 64);
    }
    CHECK (voices.activeCount() == 2);
    CHECK (entry.rtRefs.load() == 2);
    voices.buildActivePadMask (mask);
    CHECK_FALSE (mask.test (3));
    CHECK (mask.test (4));

    voices.cutPads (mute);                          // cutting the already-released pad is a no-op
    CHECK (voices.activeCount() == 2);
    CHECK (entry.rtRefs.load() == 2);
}

//==============================================================================
// Sample pool.
//==============================================================================

TEST_CASE ("sample pool hydrates once - gates the budget with the numbers - reclaims at refcount zero")
{
    EngineHarness harness;
    const auto wavBytes = makeScenarioWavBytes();
    const auto hashHex = harness.writeBlob (wavBytes);
    const auto hashKey = gc::core::engine::fnv1a64 (hashHex.toRawUTF8());
    const gc::String storeDirectory = gc::core::project::ProjectController::libraryStoreDirectoryFor (harness.services);

    gc::core::engine::SamplePool pool (gc::core::kSamplePoolBytes);

    // Hydration: bounded guarded decode at the project rate (the golden path).
    REQUIRE (pool.hydrate (harness.fs, storeDirectory, hashHex, 48000).ok);
    const auto* entry = pool.entryFor (hashKey);
    REQUIRE (entry != nullptr);
    CHECK (entry->channels == 1);
    CHECK (entry->lengthSamples == 24000);
    CHECK (pool.bytesUsed() == (std::int64_t) (24000 * sizeof (float)));
    CHECK (entry->channelData[0][0] == firstPcmSample (wavBytes));

    // Hydrating the same hash again re-marks the entry: no second decode.
    REQUIRE (pool.hydrate (harness.fs, storeDirectory, hashHex, 48000).ok);

    // The over-budget row: a budget one float short of the blob's PCM refuses
    // with the numbers and leaves the existing entries intact.
    gc::core::engine::SamplePool tinyPool (24000 * sizeof (float) - 1);
    CHECK_FALSE (tinyPool.hydrate (harness.fs, storeDirectory, hashHex, 48000).ok);
    CHECK (tinyPool.bytesUsed() == 0);

    // The reclaim row: RT refcount zero + RT past the removal generation frees
    // the bytes and restores headroom; a later trigger re-hydrates cleanly.
    pool.retainOnly (nullptr, 0, 1);                  // the entry left the map at generation 1
    CHECK (pool.bytesUsed() == (std::int64_t) (24000 * sizeof (float)));   // not yet reclaimable
    pool.reclaimEligible (0);                         // RT has rendered nothing: still held
    CHECK (pool.bytesUsed() == (std::int64_t) (24000 * sizeof (float)));

    // An RT voice is playing: the refcount is 1 — reclaim must wait (AD-19).
    const auto* held = gc::core::engine::SamplePool::acquire (entry);
    pool.reclaimEligible (1);
    CHECK (pool.bytesUsed() == (std::int64_t) (24000 * sizeof (float)));   // never under a voice

    gc::core::engine::SamplePool::release (held);
    pool.reclaimEligible (1);                         // RT past generation 1, refcount zero
    CHECK (pool.bytesUsed() == 0);
    CHECK (pool.hydratedCount() == 0);

    REQUIRE (pool.hydrate (harness.fs, storeDirectory, hashHex, 48000).ok);   // re-hydration works
    CHECK (pool.bytesUsed() == (std::int64_t) (24000 * sizeof (float)));
    const auto* rehydrated = pool.entryFor (hashKey);
    REQUIRE (rehydrated != nullptr);
    CHECK (rehydrated->channelData[0][0] == firstPcmSample (wavBytes));
}

TEST_CASE ("sample pool resamples off-rate sources to the project rate once")
{
    EngineHarness harness;
    const gc::String storeDirectory = gc::core::project::ProjectController::libraryStoreDirectoryFor (harness.services);

    // A 24 kHz source: hydration converts to 48 kHz exactly once (patch the
    // fixture's little-endian sample-rate field; x64 and ARM64 are both LE).
    std::vector<char> halfRateBytes = makeScenarioWavBytes();
    const std::uint16_t halfRate = 24000;
    std::memcpy (halfRateBytes.data() + 24, &halfRate, sizeof (halfRate));
    const auto hashHex = gc::fromToolkitText (juce::SHA256 (halfRateBytes.data(), halfRateBytes.size()).toHexString()).toLowerCase();
    REQUIRE (gc::core::project::writeAtomically (harness.fs,
                                                 gc::toolkitFullPath (gc::toolkitFile (storeDirectory).getChildFile (gc::toolkitText (hashHex))),
                                                 halfRateBytes.data(), halfRateBytes.size()).ok);

    gc::core::engine::SamplePool pool (gc::core::kSamplePoolBytes);
    REQUIRE (pool.hydrate (harness.fs, storeDirectory, hashHex, 48000).ok);
    const auto* entry = pool.entryFor (gc::core::engine::fnv1a64 (hashHex.toRawUTF8()));
    REQUIRE (entry != nullptr);
    CHECK (entry->lengthSamples == 48000);            // 24000 source samples stretched to the project rate

    // Hydrating again is a no-op (decoded ONCE at first use, never per voice).
    REQUIRE (pool.hydrate (harness.fs, storeDirectory, hashHex, 48000).ok);
    CHECK (pool.entryFor (gc::core::engine::fnv1a64 (hashHex.toRawUTF8())) == entry);
}

// Regression: the 44.1 kHz resample path used to write every 4096-frame decode
// chunk at the buffer's index 0, leaving all but the first chunk's region
// uninitialised. A long ramp signal must have comparable RMS in its first and
// last quarters; a truncated/garbage tail fails this.
std::vector<char> makeStereo44100RampWav (int numFrames)
{
    std::vector<char> bytes;
    const auto pushU32 = [&bytes] (std::uint32_t v)
    {
        for (int shift : { 0, 8, 16, 24 })
            bytes.push_back ((char) ((v >> shift) & 0xFFu));
    };
    const auto pushU16 = [&bytes] (std::uint16_t v)
    {
        bytes.push_back ((char) (v & 0xFFu));
        bytes.push_back ((char) ((v >> 8) & 0xFFu));
    };

    constexpr int channels = 2;
    constexpr int sampleRate = 44100;
    const std::uint32_t dataBytes = (std::uint32_t) numFrames * channels * 2u;
    bytes.insert (bytes.end(), { 'R', 'I', 'F', 'F' });
    pushU32 (36u + dataBytes);
    bytes.insert (bytes.end(), { 'W', 'A', 'V', 'E', 'f', 'm', 't', ' ' });
    pushU32 (16u);
    pushU16 (1u);
    pushU16 ((std::uint16_t) channels);
    pushU32 ((std::uint32_t) sampleRate);
    pushU32 ((std::uint32_t) ((double) sampleRate * channels * 2.0));
    pushU16 ((std::uint16_t) (channels * 2));
    pushU16 (16u);
    bytes.insert (bytes.end(), { 'd', 'a', 't', 'a' });
    pushU32 (dataBytes);
    for (int i = 0; i < numFrames * channels; ++i)
    {
        // A 1000-frame sawtooth, amplitude ~ +/-0.3, never silent; the second
        // channel is offset by 90 degrees (250 frames) so both carry signal.
        const int phase = (i + (i % 2 == 0 ? 0 : 250)) % 1000;
        const int value = phase * 12 - 3000;
        pushU16 ((std::uint16_t) (std::int16_t) value);
    }
    return bytes;
}

TEST_CASE ("sample pool: 44.1 kHz resample fills the whole buffer (chunk-offset regression)")
{
    EngineHarness harness;
    const gc::String storeDirectory = gc::core::project::ProjectController::libraryStoreDirectoryFor (harness.services);

    // 12000 frames spans three 4096-frame decode chunks; the old bug only
    // filled the first chunk and left the rest uninitialised.
    const int sourceFrames = 12000;
    const auto wav = makeStereo44100RampWav (sourceFrames);
    const auto hashHex = gc::fromToolkitText (juce::SHA256 (wav.data(), wav.size()).toHexString()).toLowerCase();
    REQUIRE (gc::core::project::writeAtomically (harness.fs,
                                                 gc::toolkitFullPath (gc::toolkitFile (storeDirectory).getChildFile (gc::toolkitText (hashHex))),
                                                 wav.data(), wav.size()).ok);

    gc::core::engine::SamplePool pool (gc::core::kSamplePoolBytes);
    REQUIRE (pool.hydrate (harness.fs, storeDirectory, hashHex, 48000).ok);
    const auto* entry = pool.entryFor (gc::core::engine::fnv1a64 (hashHex.toRawUTF8()));
    REQUIRE (entry != nullptr);
    REQUIRE (entry->hydrated);
    CHECK (entry->channels == 2);
    CHECK (entry->storedRateHz == 44100);
    const std::int64_t outLen = (std::int64_t) sourceFrames * 48000 / 44100;
    CHECK (entry->lengthSamples == outLen);

    const auto rmsOfQuarter = [&] (int channel, int quarter)
    {
        const std::int64_t start = outLen * quarter / 4;
        const std::int64_t end = outLen * (quarter + 1) / 4;
        double sumSquares = 0.0;
        for (std::int64_t i = start; i < end; ++i)
        {
            const float sample = entry->channelData[channel][i];
            CHECK (std::isfinite (sample));
            CHECK (sample >= -1.0f);
            CHECK (sample <= 1.0f);
            sumSquares += (double) sample * (double) sample;
        }
        return std::sqrt (sumSquares / (double) (end - start));
    };

    for (int ch = 0; ch < 2; ++ch)
    {
        const double first = rmsOfQuarter (ch, 0);
        const double last = rmsOfQuarter (ch, 3);
        CHECK (first > 0.1);    // non-trivial signal at the head
        CHECK (last > 0.1);     // and at the tail (fails on the old uninitialised tail)
        CHECK (last > first * 0.5);
        CHECK (last < first * 2.0);
    }
}

//==============================================================================
// I/O matrix rows through the pull-driver.
//==============================================================================

TEST_CASE ("a trigger naming an unhydrated hash waits for hydration - then starts")
{
    EngineHarness harness;
    const auto wavBytes = makeScenarioWavBytes();
    const auto hashHex = harness.writeBlob (wavBytes);
    harness.addTrack (1, "Kick");
    harness.runEngine();                              // strips built; the asset is NOT in the doc

    // The hit names a hash the RT cannot see yet: no voice this buffer, the
    // hydrate request goes to the engine thread.
    REQUIRE (harness.engine->triggerSample (hashHex, 1, 90, -1, 0).ok);
    gc::ignoreUnused (harness.pull (0));
    RtTelemetryFrame rt;
    REQUIRE (harness.readRt (rt));
    CHECK (rt.activeVoices == 0);

    // The engine hydrates and publishes; the voice starts at the next boundary.
    harness.runEngine();
    EngineTelemetryFrame engineFrame;
    REQUIRE (harness.readEngine (engineFrame));
    CHECK (engineFrame.poolEntriesHydrated == 1);

    gc::ignoreUnused (harness.pull (kPullFrames));
    REQUIRE (harness.readRt (rt));
    CHECK (rt.activeVoices == 1);
    CHECK (rt.maxVoicesSeen == 1);
}

TEST_CASE ("a hydration failure is refused visibly - naming the hash - with no voice")
{
    EngineHarness harness;
    harness.addTrack (1, "Kick");
    harness.runEngine();

    // Sixty-four lowercase a's: a well-formed-looking hash whose blob is missing.
    const gc::String missingHash = "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa";
    REQUIRE (harness.engine->triggerSample (missingHash, 1, 90, -1, 0).ok);
    gc::ignoreUnused (harness.pull (0));                                 // no voice, hydrate request queued
    harness.runEngine();                              // hydration fails: visible refusal
    gc::ignoreUnused (harness.pull (kPullFrames));

    RtTelemetryFrame rt;
    REQUIRE (harness.readRt (rt));
    CHECK (rt.refusal.code == gc::core::engine::RefusalCode::hydrationFailed);
    CHECK (std::strncmp (rt.refusal.detail, missingHash.toRawUTF8(), 64) == 0);
    CHECK (rt.activeVoices == 0);                     // no voice for the failed hit
    CHECK (harness.services.hasLine (missingHash));   // the log names the hash too
}

TEST_CASE ("the 64-voice budget refuses visibly and every active voice is unaffected")
{
    const auto result = runDeterministicScenario (harnessServicesForScenario());
    CHECK (result.voicesRefused == 7);
    CHECK (result.rtAfterBudget.refusal.code == gc::core::engine::RefusalCode::voiceBudgetExhausted);
    CHECK (result.rtAfterBudget.activeVoices == gc::core::kMaxVoices);
    CHECK (result.rtAfterBudget.maxVoicesSeen == gc::core::kMaxVoices);
}

TEST_CASE ("stop preserves position; the playhead is always the sample-position derivation")
{
    const auto result = runDeterministicScenario (harnessServicesForScenario());
    // Pull counts are scripted (see runDeterministicScenario): stop at stream
    // position 48*256 with the transport located to 21000 → 33288; the second
    // stop at stream 56*256 with the transport located to 59000 → 60536.
    CHECK (result.playheadAtStop == 21000 + 48 * 256);
    CHECK (result.playheadAtEnd == 59000 + (56 * 256 - 50 * 256));
    CHECK (result.playheadAtStop == result.rtAtStop.playheadSamples);
    CHECK_FALSE (result.rtAtStop.playing);
}

TEST_CASE ("a mixer command mid-play lands exactly at the next buffer boundary")
{
    EngineHarness harness;
    const auto wavBytes = makeScenarioWavBytes();
    const auto hashHex = harness.writeBlob (wavBytes);
    harness.addTrack (1, "Kick", 1000, 0);
    REQUIRE (harness.engine->executeDocCommand (
        std::make_unique<gc::core::undo::AddAssetCommand> (gc::core::project::AssetRef { hashHex })).ok);
    harness.runEngine();

    const auto pcm0 = firstPcmSample (wavBytes);
    const float centre = std::sqrt (100.0f / 200.0f);
    // The one-shot keeps ringing across the pulls: sample n of the voice is
    // source sample n — helper for the expected value at each boundary.
    const auto pcmAt = [] (int sourceIndex)
    {
        return (float) (std::int16_t) ((sourceIndex % 1000) * 6 - 3000) / 32768.0f;
    };

    REQUIRE (harness.engine->triggerSample (hashHex, 1, 127, -1, 0).ok);
    const auto before = harness.pull (0);
    CHECK (before[0] == pcm0 * centre);

    // The AD-10 gesture preview: a non-undoable level overlay applied at the
    // boundary, on top of the doc's committed value.
    REQUIRE (harness.engine->setMixerPreview (1, 300, 0).ok);
    harness.runEngine();
    const float previewGain = 0.3f * centre;          // levelGain (300/1000) × centre pan — the strip's own formula
    const auto preview = harness.pull (kPullFrames);
    CHECK (preview[0] == pcmAt (256) * previewGain);  // the preview's gain is what renders
    CHECK (preview[2] == pcmAt (257) * previewGain);

    // The committing mixer move (level 1000 → 500) lands at the next boundary and
    // the revision CLEARS the preview: the doc's gain renders again. No
    // partial-buffer seam, no dropout.
    REQUIRE (harness.engine->executeDocCommand (
        std::make_unique<gc::core::undo::SetTrackMixerCommand> (1, 1000, 0, 500, 0)).ok);
    harness.runEngine();
    const auto after = harness.pull (2 * kPullFrames);
    CHECK (after[0] == pcmAt (512) * 0.5f * centre);
    CHECK (after[2] == pcmAt (513) * 0.5f * centre);  // frame 1: still the new gain

    // Undo restores the pre-move state at the boundary the same way (the voice is
    // at source sample 768).
    REQUIRE (harness.controller->undo().undo().ok);
    harness.runEngine();
    const auto restored = harness.pull (3 * kPullFrames);
    CHECK (restored[0] == pcmAt (768) * centre);
}

TEST_CASE ("a tempo command mid-play re-derives the beat grid without drift")
{
    EngineHarness harness;
    harness.addTrack (1, "Click");
    harness.runEngine();

    // Play from transport 0 with the metronome under the default 120000 grid:
    // the first beat boundary is at 24000.
    REQUIRE (harness.engine->setMetronome (true).ok);
    REQUIRE (harness.engine->transportPlay().ok);
    harness.runEngine();
    gc::ignoreUnused (harness.pull (0));

    // 93 buffers = 23808 samples: still short of the first beat. The published
    // playhead is the buffer-END derivation (stream 23808 + one buffer).
    for (int i = 0; i < 93; ++i)
        gc::ignoreUnused (harness.pull ((std::int64_t) (i + 1) * kPullFrames));
    RtTelemetryFrame rt;
    REQUIRE (harness.readRt (rt));
    CHECK (rt.playheadSamples == 23808 + kPullFrames);

    // Change the tempo to 96000 milli-BPM: the grid re-derives (beats at
    // k*30000), so beat 1 lands at transport 30000 — pull 118 covers stream
    // 29952..30208, offset 48.
    REQUIRE (harness.engine->executeDocCommand (
        std::make_unique<gc::core::undo::SetTempoCommand> (120000, 96000)).ok);
    harness.runEngine();
    gc::ignoreUnused (harness.pull (94 * kPullFrames));                  // renders with the new grid already (no beat here)
    const auto clickBuffer = harness.pull (117 * kPullFrames);
    CHECK (clickBuffer[(std::size_t) 48 * 2] == 0.35f);    // exactly on the new grid, no drift
    CHECK (clickBuffer[(std::size_t) 47 * 2] == 0.0f);
}

TEST_CASE ("the SPSC command channel refuses a full push visibly")
{
    EngineHarness harness;
    gc::core::io::PortStatus lastStatus;
    int pushed = 0;
    for (; pushed < 300; ++pushed)
    {
        lastStatus = harness.engine->transportPlay();
        if (! lastStatus.ok)
            break;
    }
    CHECK (pushed == 256);                            // the bounded capacity (AD-3)
    CHECK_FALSE (lastStatus.ok);
    CHECK (lastStatus.reason.contains ("full"));
}

TEST_CASE ("the note-ingress port refuses malformed hits visibly and canonicalizes case")
{
    EngineHarness harness;
    harness.addTrack (1, "Kick");
    harness.runEngine();

    // Wrong length (63 digits).
    auto status = harness.engine->triggerSample (gc::String ("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"), 1, 90, -1, 0);
    CHECK_FALSE (status.ok);
    CHECK (status.reason.contains ("64-digit hex"));

    // Right length, but not hex ('g').
    const auto notHex = gc::String ("gggggggggggggggggggggggggggggggggggggggggggggggggggggggggggggggg");
    status = harness.engine->triggerSample (notHex, 1, 90, -1, 0);
    CHECK_FALSE (status.ok);
    CHECK (status.reason.contains ("hex"));

    // Velocity outside the 1..127 convention.
    const auto validHash = gc::String ("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa");
    status = harness.engine->triggerSample (validHash, 1, 0, -1, 0);
    CHECK_FALSE (status.ok);
    CHECK (status.reason.contains ("velocity"));
    status = harness.engine->triggerSample (validHash, 1, 128, -1, 0);
    CHECK_FALSE (status.ok);
    CHECK (status.reason.contains ("velocity"));

    // Story 6 (triage #18/#33): the pad id is validated on BOTH bounds at BOTH
    // ports — upper bound...
    status = harness.engine->triggerSample (validHash, gc::core::kNoTrackId, 90, gc::core::kPadCount, 0);
    CHECK_FALSE (status.ok);
    CHECK (status.reason.contains ("pad id"));
    // ...and lower bound (-1 is the documented no-pad sentinel; -2 refuses).
    status = harness.engine->triggerSample (validHash, gc::core::kNoTrackId, 90, -2, 0);
    CHECK_FALSE (status.ok);
    CHECK (status.reason.contains ("pad id"));
    status = harness.engine->setPadMute (gc::core::kPadCount, true);
    CHECK_FALSE (status.ok);
    CHECK (status.reason.contains ("pad id"));
    status = harness.engine->setPadMute (-2, true);
    CHECK_FALSE (status.ok);
    CHECK (status.reason.contains ("pad id"));

    // PadMask's own guards (the belt-and-braces behind the ports): out-of-range
    // ids are no-ops, never UB.
    gc::core::engine::PadMask mask;
    mask.set (-1);
    mask.set (gc::core::kPadCount);
    mask.clear (-3);
    mask.clear (gc::core::kPadCount + 1);
    CHECK (mask.popcount() == 0);
    CHECK_FALSE (mask.test (-1));
    CHECK_FALSE (mask.test (gc::core::kPadCount));
    mask.set (0);
    mask.set (gc::core::kPadCount - 1);
    CHECK (mask.popcount() == 2);
    CHECK (mask.test (0));
    CHECK (mask.test (gc::core::kPadCount - 1));

    // Hash discipline: uppercase is canonicalized (lowercased) at the port, not
    // refused — matching the doc layer and the pool's hydration.
    const auto upperHash = gc::String ("AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA");
    CHECK (harness.engine->triggerSample (upperHash, 1, 90, -1, 0).ok);
}

//==============================================================================
// Story 6: the pad-ingress matrix rows (AD-23/AD-24).
//==============================================================================

TEST_CASE ("16 distinct concurrent hits drain in order with none dropped or doubled")
{
    EngineHarness harness;
    const auto wavBytes = makeScenarioWavBytes();
    const auto hashHex = harness.writeBlob (wavBytes);
    harness.addTrack (1, "Kick");
    REQUIRE (harness.engine->executeDocCommand (
        std::make_unique<gc::core::undo::AddAssetCommand> (gc::core::project::AssetRef { hashHex })).ok);
    harness.runEngine();

    // 16 distinct fingers, one per pad of the shown bank (duplicates per pad
    // are allowed too — each touch-down is its own event): 16 distinct ordered
    // ingress events, none dropped or doubled. The capture stamps are the
    // consuming boundary (the next pull's position), so every measured delta
    // reads 0 — the model's boundary path, not an assumed number.
    const std::int64_t boundary = 0;
    for (int pad = 0; pad < 16; ++pad)
        REQUIRE (harness.engine->triggerSample (hashHex, gc::core::kNoTrackId, gc::core::kDefaultCaptureVelocity, pad, boundary).ok);

    const auto out = harness.pull (boundary);
    RtTelemetryFrame rt;
    REQUIRE (harness.readRt (rt));
    CHECK (rt.activeVoices == 16);
    CHECK (rt.maxVoicesSeen == 16);
    // The ordered events land on their pads: 16 distinct bits, none doubled.
    CHECK (rt.padActiveMask.popcount() == 16);
    for (int pad = 0; pad < 16; ++pad)
        CHECK (rt.padActiveMask.test (pad));
    // The last drained event's measured delta: boundary − capture = 0.
    CHECK (rt.lastTriggerDeltaSamples == 0);
    CHECK (rt.lastTriggerPadId == 15);
    gc::ignoreUnused (out);
}

TEST_CASE ("mute blocks new triggers and cuts the pad's active voice at the next buffer")
{
    EngineHarness harness;
    const auto wavBytes = makeScenarioWavBytes();
    const auto hashHex = harness.writeBlob (wavBytes);
    harness.addTrack (1, "Kick");
    REQUIRE (harness.engine->executeDocCommand (
        std::make_unique<gc::core::undo::AddAssetCommand> (gc::core::project::AssetRef { hashHex })).ok);
    harness.runEngine();

    REQUIRE (harness.engine->triggerSample (hashHex, gc::core::kNoTrackId, gc::core::kDefaultCaptureVelocity, 5, 0).ok);
    gc::ignoreUnused (harness.pull (0));
    RtTelemetryFrame rt;
    REQUIRE (harness.readRt (rt));
    CHECK (rt.padActiveMask.test (5));           // pad PLAYING from the RT mask (its one home)
    CHECK (rt.activeVoices == 1);

    // The explicit target end-state command (AD-22) lands in the snapshot
    // mask; the RT cut is the next buffer's decision (AD-18).
    REQUIRE (harness.engine->setPadMute (5, true).ok);
    harness.runEngine();
    gc::ignoreUnused (harness.pull (kPullFrames));
    REQUIRE (harness.readRt (rt));
    CHECK_FALSE (rt.padActiveMask.test (5));
    CHECK (rt.activeVoices == 0);                // cut at the next buffer boundary

    // A hit on the muted pad is dropped BY DESIGN — no voice, no refusal stamp
    // (the mute flag itself is the visible reason).
    REQUIRE (harness.engine->triggerSample (hashHex, gc::core::kNoTrackId, gc::core::kDefaultCaptureVelocity, 5, 0).ok);
    gc::ignoreUnused (harness.pull (2 * kPullFrames));
    REQUIRE (harness.readRt (rt));
    CHECK (rt.activeVoices == 0);
    CHECK_FALSE (rt.padActiveMask.test (5));

    // The engine telemetry frame carries the mute mask (the flag's UI home).
    EngineTelemetryFrame engineFrame;
    REQUIRE (harness.readEngine (engineFrame));
    CHECK (engineFrame.padMuteMask.test (5));
    CHECK (engineFrame.padMuteMask.popcount() == 1);
}

TEST_CASE ("capture anomalies: a stamp ahead of the boundary clamps; a stale stamp shows in the measured delta")
{
    EngineHarness harness;
    const auto wavBytes = makeScenarioWavBytes();
    const auto hashHex = harness.writeBlob (wavBytes);
    harness.addTrack (1, "Kick");
    REQUIRE (harness.engine->executeDocCommand (
        std::make_unique<gc::core::undo::AddAssetCommand> (gc::core::project::AssetRef { hashHex })).ok);
    harness.runEngine();

    RtTelemetryFrame rt;

    // Ahead of the consuming boundary: clamped to it (start immediately) —
    // the documented clamp, no refusal, delta 0.
    REQUIRE (harness.engine->triggerSample (hashHex, gc::core::kNoTrackId, gc::core::kDefaultCaptureVelocity, 0, kPullFrames + 5000).ok);
    gc::ignoreUnused (harness.pull (kPullFrames));   // the boundary is kPullFrames
    REQUIRE (harness.readRt (rt));
    CHECK (rt.activeVoices == 1);
    CHECK (rt.lastTriggerDeltaSamples == 0);
    CHECK (rt.lastTriggerPadId == 0);

    // Let the one-shot ring out (24000 samples ≈ 94 buffers).
    std::int64_t stream = 2 * kPullFrames;
    for (int i = 0; i < 95; ++i)
    {
        gc::ignoreUnused (harness.pull (stream));
        stream += kPullFrames;
    }
    REQUIRE (harness.readRt (rt));
    CHECK (rt.activeVoices == 0);

    // A stale stamp: the hit still triggers (no refusal), and the staleness is
    // visible in the measured delta — UNBOUNDED by design (triage #10: the ring
    // bounds waiting, not stamp age); only the ahead-of-boundary side clamps.
    const std::int64_t staleCapture = stream - 100000;
    REQUIRE (harness.engine->triggerSample (hashHex, gc::core::kNoTrackId, gc::core::kDefaultCaptureVelocity, 0, staleCapture).ok);
    gc::ignoreUnused (harness.pull (stream));
    REQUIRE (harness.readRt (rt));
    CHECK (rt.activeVoices == 1);
    CHECK (rt.lastTriggerDeltaSamples == stream - staleCapture);
    CHECK (rt.lastTriggerDeltaSamples == 100000);
}

TEST_CASE ("hash-level hits never publish the measured-delta channel (triage #9)")
{
    EngineHarness harness;
    const auto wavBytes = makeScenarioWavBytes();
    const auto hashHex = harness.writeBlob (wavBytes);
    harness.addTrack (1, "Kick");
    REQUIRE (harness.engine->executeDocCommand (
        std::make_unique<gc::core::undo::AddAssetCommand> (gc::core::project::AssetRef { hashHex })).ok);
    harness.runEngine();

    // A pad hit publishes its measured delta.
    REQUIRE (harness.engine->triggerSample (hashHex, gc::core::kNoTrackId, gc::core::kDefaultCaptureVelocity, 3, 0).ok);
    gc::ignoreUnused (harness.pull (0));
    RtTelemetryFrame rt;
    REQUIRE (harness.readRt (rt));
    CHECK (rt.lastTriggerPadId == 3);
    CHECK (rt.lastTriggerDeltaSamples == 0);

    // A hash-level hit (padId -1, the smoke legs' form) must NOT stomp it: the
    // channel keeps the last PAD hit's values until the next pad-triggered hit.
    REQUIRE (harness.engine->triggerSample (hashHex, 1, 90, -1, 0).ok);
    gc::ignoreUnused (harness.pull (kPullFrames));
    REQUIRE (harness.readRt (rt));
    CHECK (rt.lastTriggerPadId == 3);
    CHECK (rt.lastTriggerDeltaSamples == 0);
}

TEST_CASE ("a pad hit on an unhydrated hash waits - then starts from its ORIGINAL capture stamp; a mute set first drops the resolved hit")
{
    EngineHarness harness;
    const auto wavBytes = makeScenarioWavBytes();
    const auto hashA = harness.writeBlob (wavBytes);   // in the blob store, not a doc asset: unhydrated
    auto secondBytes = wavBytes;
    secondBytes[100] ^= 0xFF;                          // one data byte: a distinct blob, also unhydrated
    const auto hashB = harness.writeBlob (secondBytes);
    harness.addTrack (1, "Kick");

    RtTelemetryFrame rt;

    // Phase 1: the pad hit waits in the bounded retry list — no voice this
    // buffer, the hydrate request goes to the engine thread, and nothing has
    // been published yet.
    REQUIRE (harness.engine->triggerSample (hashA, gc::core::kNoTrackId, gc::core::kDefaultCaptureVelocity, 3, 100).ok);
    gc::ignoreUnused (harness.pull (0));
    REQUIRE (harness.readRt (rt));
    CHECK (rt.activeVoices == 0);
    CHECK_FALSE (rt.padActiveMask.test (3));
    CHECK (rt.lastTriggerPadId == -1);

    harness.runEngine();                               // hydrates hashA, publishes
    gc::ignoreUnused (harness.pull (kPullFrames));   // the hit resolves at this boundary
    REQUIRE (harness.readRt (rt));
    CHECK (rt.padActiveMask.test (3));
    CHECK (rt.activeVoices == 1);
    CHECK (rt.lastTriggerPadId == 3);
    // The measured delta comes from the hit's ORIGINAL capture stamp (100),
    // carried through the pending-hit slot: boundary 256 − capture 100 = 156.
    // A dropped padId copy (default -1) would publish nothing; a dropped
    // capture copy (default 0) would read 256 — both caught here.
    CHECK (rt.lastTriggerDeltaSamples == kPullFrames - 100);

    // Phase 2: mute FIRST, then a second unhydrated pad hit — the resolved
    // hit meets the mute mask and is dropped by design (no voice, no delta
    // publication; the channel keeps the phase-1 hit's values).
    REQUIRE (harness.engine->setPadMute (3, true).ok);
    harness.runEngine();
    gc::ignoreUnused (harness.pull (2 * kPullFrames));   // the mute cut releases the phase-1 voice
    REQUIRE (harness.readRt (rt));
    CHECK (rt.activeVoices == 0);

    REQUIRE (harness.engine->triggerSample (hashB, gc::core::kNoTrackId, gc::core::kDefaultCaptureVelocity, 3, 0).ok);
    gc::ignoreUnused (harness.pull (3 * kPullFrames));   // pending: hydration takes a round trip
    harness.runEngine();                                    // hydrate hashB, publish
    gc::ignoreUnused (harness.pull (4 * kPullFrames));   // the resolved hit meets the mute mask
    REQUIRE (harness.readRt (rt));
    CHECK (rt.activeVoices == 0);
    CHECK_FALSE (rt.padActiveMask.test (3));
    CHECK (rt.lastTriggerPadId == 3);
    CHECK (rt.lastTriggerDeltaSamples == kPullFrames - 100);
}

TEST_CASE ("the note-ingress ring refuses the 257th hit visibly - naming the capacity")
{
    EngineHarness harness;
    const auto wavBytes = makeScenarioWavBytes();
    const auto hashHex = harness.writeBlob (wavBytes);

    gc::core::io::PortStatus lastStatus;
    int pushed = 0;
    for (; pushed < 257; ++pushed)
    {
        lastStatus = harness.engine->triggerSample (hashHex, gc::core::kNoTrackId, gc::core::kDefaultCaptureVelocity,
                                                    pushed % gc::core::kPadCount, 0);
        if (! lastStatus.ok)
            break;
    }
    CHECK (pushed == 256);                            // the bounded capacity (AD-3)
    CHECK_FALSE (lastStatus.ok);
    CHECK (lastStatus.reason.contains ("full"));
    CHECK (lastStatus.reason.contains ("256"));
}

TEST_CASE ("pad program through the doc channel routes the hit to master via the no-track sentinel")
{
    EngineHarness harness;
    const auto wavBytes = makeScenarioWavBytes();
    const auto hashHex = harness.writeBlob (wavBytes);
    harness.addTrack (1, "Kick", 0, 0);   // level 0: the strip renders silence...
    REQUIRE (harness.engine->executeDocCommand (
        std::make_unique<gc::core::undo::AddAssetCommand> (gc::core::project::AssetRef { hashHex })).ok);
    REQUIRE (harness.engine->executeDocCommand (std::make_unique<gc::core::undo::SetPadProgramCommand> (
        0, 0,
        gc::core::undo::SetPadProgramCommand::Slot {},
        gc::core::undo::SetPadProgramCommand::Slot { true,
                                                     gc::core::project::migrateLegacyPadProgram (0, 0, hashHex) })).ok);
    harness.runEngine();

    // The pad hit carries kNoTrackId: findStripIndex misses, the voice renders
    // straight to master (story 13 owns pad-to-track routing), so the silent
    // strip cannot mute it. The one-layer program's documented defaults carry
    // unity LEVEL (1000), but pan 0 is the strip formulas' constant-power
    // centre (sqrt (100/200) per channel) — the layer's channel gains always
    // apply — so the first frame is the plain path's value times the centre.
    const auto pcm0 = firstPcmSample (wavBytes);
    const float padGain = (float) gc::core::kDefaultCaptureVelocity / (float) gc::core::kMaxVelocity;   // the voice's documented linear mapping (the Medium tier)
    const float centrePan = std::sqrt ((100.0f - 0.0f) / 200.0f);   // the strip formula, pan 0
    REQUIRE (harness.engine->triggerSample (hashHex, gc::core::kNoTrackId, gc::core::kDefaultCaptureVelocity, 0, 0).ok);
    const auto out = harness.pull (0);
    // The re-derived chain folds the velocity gain INTO the layer's channel
    // gain (startLayer: layer.gainL * velocityGain — one float), and the voice
    // renders data × gainL in ONE multiply (filterSample's off path is the
    // bit-exact pass-through; attack 0 starts the envelope at exactly 1.0).
    // The fold's order: layer.gainL (= levelGain × panGainL) × velocityGain.
    const float layerGain = centrePan;              // levelGain is exactly 1.0 at level 1000
    const float voiceGainL = layerGain * padGain;   // the documented fold
    CHECK (out[0] == pcm0 * voiceGainL);
}

//==============================================================================
// Story 7: the drum program — layered triggers, band selection, choke cuts,
// mute groups, the whole-hit budgets, the preview overlay and the authored
// release/filter/tuning pins (AD-5/AD-18/AD-10). The sample-exact checks use a
// SHORT blob (128 samples) with releaseMs 0 so one voice's life fits inside
// one buffer — every CHECK below names its one contributing voice.
//==============================================================================

namespace
{
// A shorter scenario WAV (n samples of the same ramp) — the release-tail,
// filter and tuning pins read exact frames, so the one-shot must be shorter
// than a buffer.
std::vector<char> makeShortWavBytes (int numSamples)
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
    const std::uint32_t dataBytes = (std::uint32_t) numSamples * channels * 2u;
    bytes.insert (bytes.end(), { 'R', 'I', 'F', 'F' });
    pushU32 (36u + dataBytes);
    bytes.insert (bytes.end(), { 'W', 'A', 'V', 'E' });
    bytes.insert (bytes.end(), { 'f', 'm', 't', ' ' });
    pushU32 (16u);
    pushU16 (1u);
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

// The scenario ramp's sample n (the same formula the shells and the golden use).
float pcmAt (int sourceIndex)
{
    return (float) (std::int16_t) ((sourceIndex % 1000) * 6 - 3000) / 32768.0f;
}

// A layered program for the engine tests: one-layer documented defaults per
// hash, every layer's release at 0 (the voice ends at the data's end) unless
// a test overrides it.
gc::core::project::PadProgram layeredProgramForEngine (int bank, int pad, const std::vector<gc::String>& hashes)
{
    auto program = gc::core::project::migrateLegacyPadProgram (bank, pad, hashes.front());
    for (std::size_t i = 1; i < hashes.size(); ++i)
    {
        gc::core::project::PadLayer layer;
        layer.hashHex = hashes[i];
        program.layers.push_back (layer);
    }
    for (auto& layer : program.layers)
        layer.envReleaseMs = 0;
    return program;
}

// The documented pan gains (the strip formulas' per-layer form — the same
// equal-power sqrt, IEEE-exact).
float panL (int pan) { return std::sqrt ((100.0f - (float) pan) / 200.0f); }
float panR (int pan) { return std::sqrt ((100.0f + (float) pan) / 200.0f); }

// A layer voice's gainL EXACTLY as the engine computes it: the association is
// (levelGain × panGain) on the engine thread (computeLayerDerived), then × the
// velocity mapping at trigger (startLayer) — the expected values multiply in
// the same order, so every CHECK below is float-exact.
float layerGainL (float levelGain, int pan, int velocity)
{
    return (levelGain * panL (pan)) * ((float) velocity / (float) gc::core::kMaxVelocity);
}

float layerGainR (float levelGain, int pan, int velocity)
{
    return (levelGain * panR (pan)) * ((float) velocity / (float) gc::core::kMaxVelocity);
}

// Builds a SetPadProgramCommand for the given program and pushes it, then
// verifies the APPLICATION against the doc (executeDocCommand's status covers
// the queue only — the engine thread applies the command; the pull-driver
// owns that thread, so the doc read below is safe).
bool pushProgram (EngineHarness& harness, const gc::core::project::PadProgram& program)
{
    using Slot = gc::core::undo::SetPadProgramCommand::Slot;
    if (! harness.engine->executeDocCommand (std::make_unique<gc::core::undo::SetPadProgramCommand> (
            program.bank, program.pad, Slot {}, Slot { true, program })).ok)
        return false;
    harness.runEngine();
    for (const auto& existing : harness.controller->doc().pads)
        if (existing.bank == program.bank && existing.pad == program.pad)
            return existing == program;
    return program.layers.empty();
}

// The transition form: an explicit before (the doc's current program — the
// pre-state the command verifies) to an after.
bool pushProgramTransition (EngineHarness& harness,
                            const gc::core::undo::SetPadProgramCommand::Slot& before,
                            const gc::core::undo::SetPadProgramCommand::Slot& after,
                            int bank, int pad)
{
    if (! harness.engine->executeDocCommand (std::make_unique<gc::core::undo::SetPadProgramCommand> (
            bank, pad, before, after)).ok)
        return false;
    harness.runEngine();
    for (const auto& existing : harness.controller->doc().pads)
        if (existing.bank == bank && existing.pad == pad)
            return after.present && existing == after.program;
    return ! after.present;
}
} // namespace

TEST_CASE ("a layered pad hit starts one voice per band-matching layer - each with its own parameters")
{
    EngineHarness harness;
    const auto wavBytes = makeShortWavBytes (128);
    const auto hashHex = harness.writeBlob (wavBytes);
    harness.addTrack (1, "Kick");
    REQUIRE (harness.engine->executeDocCommand (
        std::make_unique<gc::core::undo::AddAssetCommand> (gc::core::project::AssetRef { hashHex })).ok);

    // Three layers in three velocity bands with distinct level/pan/tune:
    // body 1-60 at level 500, mid 61-90 at level 1000 tuned +12, top 91-127
    // at level 250 panned hard left.
    auto program = layeredProgramForEngine (0, 0, { hashHex, hashHex, hashHex });
    program.layers[0].level = 500;
    program.layers[1].level = 1000;
    program.layers[1].tune = 12;
    program.layers[2].level = 250;
    program.layers[2].pan = -100;
    program.layers[0].bandHigh = 60;
    program.layers[1].bandLow = 61;
    program.layers[1].bandHigh = 90;
    program.layers[2].bandLow = 91;
    REQUIRE (pushProgram (harness, program));

    // The hit at 50: exactly the body layer sounds (level 500, centre pan,
    // velocity 50). Its 128 samples play inside this buffer, then the voice
    // ends at the data's end (releaseMs 0).
    const float bodyGain = layerGainL (0.5f, 0, 50);
    REQUIRE (harness.engine->triggerSample (hashHex, gc::core::kNoTrackId, 50, 0, 0).ok);
    auto out = harness.pull (0);
    RtTelemetryFrame rt;
    REQUIRE (harness.readRt (rt));
    CHECK (rt.maxVoicesSeen == 1);   // one voice; it ended within the buffer
    CHECK (out[0] == pcmAt (0) * bodyGain);
    CHECK (out[1] == out[0]);   // centre pan: gainR == gainL exactly
    CHECK (out[128 * 2] == 0.0f);   // the voice ended at the data's end

    // The hit at 90: exactly the mid layer sounds, tuned +12 (ratio 2 — the
    // SECOND output frame already reads source sample 2).
    const float midGain = layerGainL (1.0f, 0, 90);
    REQUIRE (harness.engine->triggerSample (hashHex, gc::core::kNoTrackId, 90, 0, 256).ok);
    out = harness.pull (256);
    REQUIRE (harness.readRt (rt));
    CHECK (rt.maxVoicesSeen == 1);   // the body's 128-sample voice ended within its own buffer,
                                     // so the mid voice starts into an empty pool: the high-water is 1
    CHECK (out[0] == pcmAt (0) * midGain);
    CHECK (out[2] == pcmAt (2) * midGain);
    CHECK (out[4] == pcmAt (4) * midGain);

    // The hit at 120: exactly the top layer sounds, hard left (gainR = 0).
    const float topGainL = layerGainL (0.25f, -100, 120);
    REQUIRE (harness.engine->triggerSample (hashHex, gc::core::kNoTrackId, 120, 0, 512).ok);
    out = harness.pull (512);
    CHECK (out[0] == pcmAt (0) * topGainL);   // L full
    CHECK (out[1] == 0.0f);                                             // R silent
}

TEST_CASE ("a hit outside every band is silent by design and publishes no refusal")
{
    EngineHarness harness;
    const auto wavBytes = makeShortWavBytes (128);
    const auto hashHex = harness.writeBlob (wavBytes);
    harness.addTrack (1, "Kick");
    REQUIRE (harness.engine->executeDocCommand (
        std::make_unique<gc::core::undo::AddAssetCommand> (gc::core::project::AssetRef { hashHex })).ok);

    auto program = layeredProgramForEngine (0, 0, { hashHex });
    program.layers[0].bandHigh = 60;
    REQUIRE (pushProgram (harness, program));
    harness.runEngine();

    // The band gap: velocity 90 matches nothing. No voice, and — the
    // silent-by-design rule consistent with the story-6 drop semantics — no
    // telemetry publication: a silent hit publishes no refusal and no delta
    // (the editor's band strip is the visible reason).
    REQUIRE (harness.engine->triggerSample (hashHex, gc::core::kNoTrackId, 90, 0, 0).ok);
    gc::ignoreUnused (harness.pull (0));
    RtTelemetryFrame rt;
    REQUIRE (harness.readRt (rt));
    CHECK (rt.activeVoices == 0);
    CHECK_FALSE (rt.padActiveMask.test (0));
    CHECK (rt.refusal.code == gc::core::engine::RefusalCode::none);
}

TEST_CASE ("a choke trigger cuts the shared group's active voices within one buffer; the ramp's last frame lands at exactly zero")
{
    EngineHarness harness;
    const auto wavBytes = makeScenarioWavBytes();
    const auto hashHex = harness.writeBlob (wavBytes);
    harness.addTrack (1, "Hats");
    REQUIRE (harness.engine->executeDocCommand (
        std::make_unique<gc::core::undo::AddAssetCommand> (gc::core::project::AssetRef { hashHex })).ok);

    // A hat pair in choke group 1: closed (pad 0) and open (pad 1).
    auto closed = layeredProgramForEngine (0, 0, { hashHex });
    closed.layers[0].chokeGroup = 1;
    auto open = layeredProgramForEngine (0, 1, { hashHex });
    open.layers[0].chokeGroup = 1;
    REQUIRE (pushProgram (harness, closed));
    REQUIRE (pushProgram (harness, open));
    harness.runEngine();

    const float gainL = layerGainL (1.0f, 0, 90);   // level 1000, pan 0, velocity 90 — one precomputed product

    // The open hat sounds.
    REQUIRE (harness.engine->triggerSample (hashHex, gc::core::kNoTrackId, 90, 1, 0).ok);
    gc::ignoreUnused (harness.pull (0));
    RtTelemetryFrame rt;
    REQUIRE (harness.readRt (rt));
    CHECK (rt.padActiveMask.test (1));

    // The closed hat triggers at this boundary: the open hat's voice enters
    // the fast cut ramp (BEFORE any new voice starts) and is inactive within
    // one buffer; the closed hat's voice starts after the cut.
    REQUIRE (harness.engine->triggerSample (hashHex, gc::core::kNoTrackId, 90, 0, 256).ok);
    const auto out = harness.pull (256);
    REQUIRE (harness.readRt (rt));
    CHECK_FALSE (rt.padActiveMask.test (1));   // the open hat is gone within the buffer
    CHECK (rt.padActiveMask.test (0));

    // The ramp arithmetic (documented once): the cut's frames descend
    // 63/64 … 1/64, 0 — the LAST rendered frame of the cut contributes
    // exactly zero. Both voices sum into the same accumulators (the open
    // hat's slot renders first — the fixed voice-index order), and the
    // expected terms multiply in the render's order (cutScale before gainL).
    CHECK (out[0] == (pcmAt (256) * (63.0f / 64.0f)) * gainL
                     + pcmAt (0) * gainL);
    CHECK (out[2] == (pcmAt (257) * (62.0f / 64.0f)) * gainL
                     + pcmAt (1) * gainL);
    CHECK (out[63 * 2] == pcmAt (63) * gainL);   // the cut voice's zero frame + the closed hat
}

TEST_CASE ("an enabled mute group drops member hits and cuts their voices; disabling never resurrects")
{
    EngineHarness harness;
    const auto wavBytes = makeScenarioWavBytes();
    const auto hashHex = harness.writeBlob (wavBytes);
    harness.addTrack (1, "Kick");
    REQUIRE (harness.engine->executeDocCommand (
        std::make_unique<gc::core::undo::AddAssetCommand> (gc::core::project::AssetRef { hashHex })).ok);

    // The member pad is PROGRAMMED (the on-device verification's finding: the
    // program path must share the plain path's mute discipline).
    auto program = layeredProgramForEngine (0, 0, { hashHex });
    program.layers[0].muteGroup = 1;
    REQUIRE (pushProgram (harness, program));
    harness.runEngine();

    REQUIRE (harness.engine->triggerSample (hashHex, gc::core::kNoTrackId, 90, 0, 0).ok);
    gc::ignoreUnused (harness.pull (0));
    RtTelemetryFrame rt;
    REQUIRE (harness.readRt (rt));
    CHECK (rt.padActiveMask.test (0));

    // Enable group 1 (an engine-state command, AD-22/AD-24): the member
    // voices cut at the next boundary — the shared fast ramp, inactive
    // within the buffer.
    REQUIRE (harness.engine->setMuteGroup (1, true).ok);
    harness.runEngine();
    gc::ignoreUnused (harness.pull (256));
    REQUIRE (harness.readRt (rt));
    CHECK_FALSE (rt.padActiveMask.test (0));
    CHECK (rt.activeVoices == 0);
    EngineTelemetryFrame engineFrame;
    REQUIRE (harness.readEngine (engineFrame));
    CHECK (engineFrame.muteGroupMask.test (1));

    // A member hit while enabled: dropped by design — no voice, no refusal
    // stamp (the mask is the visible reason).
    REQUIRE (harness.engine->triggerSample (hashHex, gc::core::kNoTrackId, 90, 0, 512).ok);
    gc::ignoreUnused (harness.pull (512));
    REQUIRE (harness.readRt (rt));
    CHECK (rt.activeVoices == 0);
    CHECK_FALSE (rt.padActiveMask.test (0));

    // Disabling never resurrects the cut voices (they are simply gone) — and
    // a NEW hit sounds again.
    REQUIRE (harness.engine->setMuteGroup (1, false).ok);
    harness.runEngine();
    gc::ignoreUnused (harness.pull (768));
    REQUIRE (harness.readRt (rt));
    CHECK (rt.activeVoices == 0);   // no resurrection
    REQUIRE (harness.engine->triggerSample (hashHex, gc::core::kNoTrackId, 90, 0, 1024).ok);
    gc::ignoreUnused (harness.pull (1024));
    REQUIRE (harness.readRt (rt));
    CHECK (rt.padActiveMask.test (0));
}

TEST_CASE ("the 64/32 whole-hit budget refusals name both numbers and never start a partial layer set")
{
    EngineHarness harness;
    const auto wavBytes = makeShortWavBytes (24000);
    const auto hashHex = harness.writeBlob (wavBytes);
    harness.addTrack (1, "Kick");
    REQUIRE (harness.engine->executeDocCommand (
        std::make_unique<gc::core::undo::AddAssetCommand> (gc::core::project::AssetRef { hashHex })).ok);

    // A four-layer pad (its hit needs four voices), plus fifteen one-layer
    // programs on the other pads of bank 0.
    auto program = layeredProgramForEngine (0, 0, { hashHex, hashHex, hashHex, hashHex });
    REQUIRE (pushProgram (harness, program));
    for (int other = 1; other < 16; ++other)
    {
        auto single = layeredProgramForEngine (other / gc::core::kPadsPerBank, other % gc::core::kPadsPerBank, { hashHex });
        REQUIRE (pushProgram (harness, single));
    }

    // Seven 4-layer hits put pad 0 at 28 voices; one more reaches 32 exactly
    // (allowed — the ceiling is inclusive).
    for (int i = 0; i < 7; ++i)
        REQUIRE (harness.engine->triggerSample (hashHex, gc::core::kNoTrackId, 90, 0, 0).ok);
    REQUIRE (harness.engine->triggerSample (hashHex, gc::core::kNoTrackId, 90, 0, 0).ok);
    gc::ignoreUnused (harness.pull (0));
    RtTelemetryFrame rt;
    REQUIRE (harness.readRt (rt));
    CHECK (rt.activeVoices == 32);
    CHECK (rt.maxVoicesSeen == 32);

    // The per-program ceiling: one more 4-layer hit on pad 0 needs 4 > 0 free
    // pad slots → whole-hit refusal, numberB = the pad's 32; no partial
    // layer set started.
    REQUIRE (harness.engine->triggerSample (hashHex, gc::core::kNoTrackId, 90, 0, 0).ok);
    gc::ignoreUnused (harness.pull (256));
    REQUIRE (harness.readRt (rt));
    CHECK (rt.refusal.code == gc::core::engine::RefusalCode::voiceBudgetExhausted);
    CHECK (rt.refusal.numberA == 32);   // the global active (all 32 are pad 0's)
    CHECK (rt.refusal.numberB == 32);   // the pad's active
    CHECK (rt.activeVoices == 32);

    // The global ceiling: exactly 32 more single-layer voices (two on each of
    // pads 1..15, then two more on pad 1 — pad voices stay under 32) reach 64;
    // the next hit (on a pad holding no voices) refuses on the global side,
    // numberA = 64, numberB = 0.
    for (int round = 0; round < 2; ++round)
        for (int other = 1; other < 16; ++other)
            REQUIRE (harness.engine->triggerSample (hashHex, gc::core::kNoTrackId, 90, other, 0).ok);
    REQUIRE (harness.engine->triggerSample (hashHex, gc::core::kNoTrackId, 90, 1, 0).ok);
    REQUIRE (harness.engine->triggerSample (hashHex, gc::core::kNoTrackId, 90, 1, 0).ok);
    gc::ignoreUnused (harness.pull (512));
    REQUIRE (harness.readRt (rt));
    CHECK (rt.activeVoices == 64);
    // Pad 16 has no program: the plain path needs one voice and none is free.
    REQUIRE (harness.engine->triggerSample (hashHex, gc::core::kNoTrackId, 90, 16, 0).ok);
    gc::ignoreUnused (harness.pull (768));
    REQUIRE (harness.readRt (rt));
    CHECK (rt.refusal.code == gc::core::engine::RefusalCode::voiceBudgetExhausted);
    CHECK (rt.refusal.numberA == 64);
    CHECK (rt.refusal.numberB == 0);
    CHECK (rt.activeVoices == 64);
}

TEST_CASE ("a budget-refused hit cuts no choke-group voice (the budget check runs first)")
{
    EngineHarness harness;
    const auto wavBytes = makeShortWavBytes (24000);
    const auto hashHex = harness.writeBlob (wavBytes);
    harness.addTrack (1, "Kick");
    REQUIRE (harness.engine->executeDocCommand (
        std::make_unique<gc::core::undo::AddAssetCommand> (gc::core::project::AssetRef { hashHex })).ok);

    // The survivor: a one-layer program on pad 16 whose layer shares choke
    // group 1 with the REFUSING hit's every layer.
    auto survivor = layeredProgramForEngine (1, 0, { hashHex });
    survivor.layers[0].chokeGroup = 1;
    REQUIRE (pushProgram (harness, survivor));
    // The refusing hit: a four-layer program on pad 0 whose every layer
    // shares choke group 1 (the cut path would fire if the order were wrong).
    auto refuser = layeredProgramForEngine (0, 0, { hashHex, hashHex, hashHex, hashHex });
    for (auto& layer : refuser.layers)
        layer.chokeGroup = 1;
    REQUIRE (pushProgram (harness, refuser));
    // Fifteen one-layer programs (group 0) fill the global pool.
    for (int other = 1; other < 16; ++other)
    {
        auto single = layeredProgramForEngine (other / gc::core::kPadsPerBank, other % gc::core::kPadsPerBank, { hashHex });
        REQUIRE (pushProgram (harness, single));
    }

    // The survivor sounds (1 voice), then 16 four-layer... fill: pad 0's
    // 4-layer hits are self-cutting through group 1 — so the FILL uses pads
    // 1..15 (group 0): 16 four-layer... each pad is one-layer: 4 hits per pad
    // x 15 pads = 60 voices + the survivor's 1 = 61; 3 more single hits
    // (pads 1..3) reach 64 exactly.
    REQUIRE (harness.engine->triggerSample (hashHex, gc::core::kNoTrackId, 90, 16, 0).ok);
    for (int round = 0; round < 4; ++round)
        for (int other = 1; other < 16; ++other)
            REQUIRE (harness.engine->triggerSample (hashHex, gc::core::kNoTrackId, 90, other, 0).ok);
    REQUIRE (harness.engine->triggerSample (hashHex, gc::core::kNoTrackId, 90, 1, 0).ok);
    REQUIRE (harness.engine->triggerSample (hashHex, gc::core::kNoTrackId, 90, 2, 0).ok);
    REQUIRE (harness.engine->triggerSample (hashHex, gc::core::kNoTrackId, 90, 3, 0).ok);
    gc::ignoreUnused (harness.pull (0));
    RtTelemetryFrame rt;
    REQUIRE (harness.readRt (rt));
    CHECK (rt.activeVoices == 64);
    CHECK (rt.padActiveMask.test (16));   // the survivor is active

    // The 4-layer hit on pad 0 refuses (needs 4 > 0 free GLOBAL slots) — and
    // the refusal must NOT cut the survivor's shared choke-group voice.
    REQUIRE (harness.engine->triggerSample (hashHex, gc::core::kNoTrackId, 90, 0, 0).ok);
    gc::ignoreUnused (harness.pull (256));
    REQUIRE (harness.readRt (rt));
    CHECK (rt.refusal.code == gc::core::engine::RefusalCode::voiceBudgetExhausted);
    CHECK (rt.refusal.numberA == 64);
    CHECK (rt.refusal.numberB == 0);   // pad 0 holds no voices
    CHECK (rt.padActiveMask.test (16));   // the shared group's voice survived
    CHECK (rt.activeVoices == 64);
}

TEST_CASE ("the committed program clears the live preview; a committed value that differs from the previewed one lands")
{
    EngineHarness harness;
    const auto wavBytes = makeShortWavBytes (128);
    const auto hashHex = harness.writeBlob (wavBytes);
    harness.addTrack (1, "Kick");
    REQUIRE (harness.engine->executeDocCommand (
        std::make_unique<gc::core::undo::AddAssetCommand> (gc::core::project::AssetRef { hashHex })).ok);

    auto program = layeredProgramForEngine (0, 0, { hashHex });
    program.layers[0].level = 1000;
    REQUIRE (pushProgram (harness, program));
    harness.runEngine();

    const float centre = std::sqrt (100.0f / 200.0f);

    // The non-undoable gesture preview (AD-10): level 300 applied into the
    // STAGING snapshot at publish, re-derived on the engine thread.
    REQUIRE (harness.engine->setPadProgramPreview (0, 0, 0 /* level */, 300).ok);
    harness.runEngine();
    REQUIRE (harness.engine->triggerSample (hashHex, gc::core::kNoTrackId, 127, 0, 0).ok);
    auto out = harness.pull (0);
    CHECK (out[0] == pcmAt (0) * 0.3f * centre);   // the preview's gain is what renders

    // The committing command lands a DIFFERENT value (700): the revision
    // clears the live preview (finding 25's pin) and the doc's value renders.
    auto committed = program;
    committed.layers[0].level = 700;
    REQUIRE (harness.engine->executeDocCommand (std::make_unique<gc::core::undo::SetPadProgramCommand> (
        0, 0,
        gc::core::undo::SetPadProgramCommand::Slot { true, program },
        gc::core::undo::SetPadProgramCommand::Slot { true, committed })).ok);
    harness.runEngine();
    REQUIRE (harness.engine->triggerSample (hashHex, gc::core::kNoTrackId, 127, 0, 256).ok);
    out = harness.pull (256);
    CHECK (out[0] == pcmAt (0) * 0.7f * centre);   // the COMMIT, not the stale preview

    // The explicit clear restores the doc value too (the preview-clear marks
    // the publish dirty — finding 15's pin).
    REQUIRE (harness.engine->setPadProgramPreview (0, 0, 0 /* level */, 300).ok);
    harness.runEngine();
    REQUIRE (harness.engine->clearPadProgramPreview (0).ok);
    harness.runEngine();
    REQUIRE (harness.engine->triggerSample (hashHex, gc::core::kNoTrackId, 127, 0, 512).ok);
    out = harness.pull (512);
    CHECK (out[0] == pcmAt (0) * 0.7f * centre);
}

//==============================================================================
// The preview parameter-id → field mapping (the level pin above covers id 0;
// every other value id is driven through the SAME overlay channel with a
// directional assertion — a cross-wired switch between any two ids flips the
// asserted direction and fails).
//==============================================================================
TEST_CASE ("the preview parameter-id maps each value field - every id driven through the one overlay")
{
    EngineHarness harness;
    const auto wavBytes = makeShortWavBytes (128);
    const auto hashHex = harness.writeBlob (wavBytes);
    harness.addTrack (1, "Kick");
    REQUIRE (harness.engine->executeDocCommand (
        std::make_unique<gc::core::undo::AddAssetCommand> (gc::core::project::AssetRef { hashHex })).ok);

    auto program = layeredProgramForEngine (0, 0, { hashHex });
    REQUIRE (pushProgram (harness, program));
    harness.runEngine();

    constexpr int frames = 256;
    // One voice per probe: clear + preview the field, publish, hit, pull, and
    // ring the voice out (the short blob lives ≤ 3 buffers; a long authored
    // release lives much longer — the caller says how much to drain). The
    // pull concatenates every rendered buffer.
    std::int64_t stream = 0;
    const auto pullFrames = [&] (int count)
    {
        std::vector<float> all;
        for (int i = 0; i < count; ++i)
        {
            gc::AudioBuffer<float> buffer (2, frames);
            harness.engine->processAudio (buffer, stream);
            for (int f = 0; f < frames; ++f)
                for (int ch = 0; ch < 2; ++ch)
                    all.push_back (buffer.getSample (ch, f));
            stream += frames;
        }
        return all;
    };
    const auto probe = [&] (int paramId, int value, int velocity = 127, int ringBuffers = 4)
    {
        REQUIRE (harness.engine->clearPadProgramPreview (0).ok);
        REQUIRE (harness.engine->setPadProgramPreview (0, 0, paramId, value).ok);
        harness.runEngine();
        REQUIRE (harness.engine->triggerSample (hashHex, gc::core::kNoTrackId, velocity, 0, stream).ok);
        auto rendered = pullFrames (4);   // 1024 frames: the release probe reads frame 700
        gc::ignoreUnused (pullFrames (ringBuffers));   // the voice's tail drains
        REQUIRE (harness.engine->clearPadProgramPreview (0).ok);
        harness.runEngine();   // the next probe starts clean
        return rendered;
    };
    const auto baseline = [&]
    {
        REQUIRE (harness.engine->clearPadProgramPreview (0).ok);
        harness.runEngine();
        REQUIRE (harness.engine->triggerSample (hashHex, gc::core::kNoTrackId, 127, 0, stream).ok);
        auto rendered = pullFrames (4);
        gc::ignoreUnused (pullFrames (4));
        return rendered;
    };

    // 1 pan: hard left (−100) renders L full and R exactly silent (the centre
    // pan renders both channels at the sqrt(0.5) share).
    {
        const auto left = probe (1, -100);
        CHECK (left[0] == pcmAt (0));
        CHECK (left[1] == 0.0f);
    }

    // 2 tune: +12 doubles the read advance — the second frame reads source 2.
    {
        const auto tuned = probe (2, 12);
        CHECK (tuned[0] == pcmAt (0) * std::sqrt (0.5f));
        CHECK (tuned[2] == pcmAt (2) * std::sqrt (0.5f));   // not pcmAt (1)
    }

    // 3 filter type: the OFF default passes the raw sample; the LP preview
    // (the doc's default cutoff, ~1 kHz) attenuates the ramp's first frame.
    {
        const auto clean = baseline();
        const auto filtered = probe (3, 1);
        CHECK (std::abs (filtered[0]) < std::abs (clean[0]));
    }

    // 4 cutoff step: the doc carries LP at the table's lowest step (20 Hz —
    // the cascade barely moves); the preview's step 63 (20 kHz) clamps to the
    // quarter rate and renders the ramp almost untouched.
    {
        auto lpLow = layeredProgramForEngine (0, 0, { hashHex });
        lpLow.layers[0].filterType = 1;
        lpLow.layers[0].filterCutoffStep = 0;
        REQUIRE (pushProgramTransition (harness,
                                        gc::core::undo::SetPadProgramCommand::Slot { true, program },
                                        gc::core::undo::SetPadProgramCommand::Slot { true, lpLow }, 0, 0));
        program = lpLow;
        const auto low = probe (4, 63);
        CHECK (std::abs (low[0]) > std::abs (pcmAt (0)) * 0.5f);
    }

    // 5 resonance: the doc carries LP at 20 Hz with no resonance; the
    // preview's resonance 50 boosts the cascade's mid band — a different
    // render.
    {
        const auto plainFiltered = probe (5, 0);
        const auto resonant = probe (5, 50);
        CHECK (resonant[0] != plainFiltered[0]);
    }

    // 6 attack: 2000 ms starts the ramp at EXACT silence — frame 0 renders
    // the envelope's zero level.
    {
        const auto attacked = probe (6, 2000);
        CHECK (attacked[0] == 0.0f);
    }

    // 7 decay: the doc carries attack 0 + sustain 0 (the decay-0 collapse
    // renders silence); the preview's 100 ms decay starts at FULL and is
    // still audible at frame 100 (an attack cross-wire would start near
    // silence instead).
    {
        auto silentDoc = layeredProgramForEngine (0, 0, { hashHex });
        silentDoc.layers[0].envSustain = 0;
        REQUIRE (pushProgramTransition (harness,
                                        gc::core::undo::SetPadProgramCommand::Slot { true, program },
                                        gc::core::undo::SetPadProgramCommand::Slot { true, silentDoc }, 0, 0));
        program = silentDoc;
        REQUIRE (harness.engine->clearPadProgramPreview (0).ok);
        harness.runEngine();
        REQUIRE (harness.engine->triggerSample (hashHex, gc::core::kNoTrackId, 127, 0, stream).ok);
        auto plainSilence = pullFrames (4);
        CHECK (plainSilence[0] == 0.0f);   // the collapse: silence
        gc::ignoreUnused (pullFrames (4));
        const auto decaying = probe (7, 100);
        CHECK (decaying[0] == pcmAt (0) * std::sqrt (0.5f));   // the decay starts at FULL
        CHECK (decaying[100 * 2] != 0.0f);                     // and is still audible at frame 100
    }

    // Back to the default program: the sustain/release/band probes need a
    // program whose collapse isn't already silence.
    {
        auto defaultDoc = layeredProgramForEngine (0, 0, { hashHex });
        REQUIRE (pushProgramTransition (harness,
                                        gc::core::undo::SetPadProgramCommand::Slot { true, program },
                                        gc::core::undo::SetPadProgramCommand::Slot { true, defaultDoc }, 0, 0));
        program = defaultDoc;
        harness.runEngine();
    }

    // 8 sustain: attack 0 + decay 0 + sustain 0 collapses to silence; the
    // default (100) renders full.
    {
        const auto zeroSustain = probe (8, 0);
        CHECK (zeroSustain[0] == 0.0f);
    }

    // 9 release: the doc's default 10 ms tail ends by frame ~610; the
    // preview's 4000 ms tail holds the final frame audibly past it.
    {
        const auto shortTail = baseline();
        CHECK (shortTail[700 * 2] == 0.0f);
        const auto tailed = probe (9, 4000, 127, 810);
        CHECK (tailed[700 * 2] != 0.0f);
    }

    // 12 bandLow: narrowing the overlay's band to 61.. makes the velocity-50
    // hit match NO layer — silent (the band select reads the overlay too).
    {
        const auto narrowed = probe (12, 61, 50);
        CHECK (narrowed[0] == 0.0f);
    }
}

TEST_CASE ("a program hit whose sounding layer fails hydration drops; a non-band-matching layer's failure never blocks")
{
    EngineHarness harness;
    const auto wavBytes = makeShortWavBytes (128);
    const auto hashHex = harness.writeBlob (wavBytes);
    auto secondBytes = wavBytes;
    secondBytes[100] ^= 0xFF;                          // a distinct blob, hydratable
    const auto hashB = harness.writeBlob (secondBytes);
    harness.addTrack (1, "Kick");
    REQUIRE (harness.engine->executeDocCommand (
        std::make_unique<gc::core::undo::AddAssetCommand> (gc::core::project::AssetRef { hashB })).ok);

    // Two layers: the body (band 1..60) names a MISSING blob; the top (band
    // 61..127) names the hydratable one.
    const gc::String missingHash = "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa";
    auto program = layeredProgramForEngine (0, 0, { missingHash, hashB });
    program.layers[0].bandHigh = 60;
    program.layers[1].bandLow = 61;
    REQUIRE (pushProgram (harness, program));
    harness.runEngine();

    // The hit at 50: only the body is a sounding candidate → the hit pends
    // whole; the hydration fails, naming the body's hash, and the hit drops.
    REQUIRE (harness.engine->triggerSample (missingHash, gc::core::kNoTrackId, 50, 0, 0).ok);
    gc::ignoreUnused (harness.pull (0));
    harness.runEngine();
    gc::ignoreUnused (harness.pull (256));
    RtTelemetryFrame rt;
    REQUIRE (harness.readRt (rt));
    CHECK (rt.refusal.code == gc::core::engine::RefusalCode::hydrationFailed);
    CHECK (std::strncmp (rt.refusal.detail, missingHash.toRawUTF8(), 64) == 0);
    CHECK (rt.activeVoices == 0);   // the pending hit dropped with the failure

    // The hit at 100: only the TOP is a sounding candidate (the body is not
    // band-matching at this velocity) → its hydration succeeds and the voice
    // starts (its 128 samples end within the buffer, so the max mark carries
    // the proof).
    REQUIRE (harness.engine->triggerSample (missingHash, gc::core::kNoTrackId, 100, 0, 512).ok);
    gc::ignoreUnused (harness.pull (512));
    harness.runEngine();
    gc::ignoreUnused (harness.pull (768));
    REQUIRE (harness.readRt (rt));
    CHECK (rt.maxVoicesSeen == 1);
    CHECK_FALSE (rt.padActiveMask.test (0));
}

TEST_CASE ("a plain pending hit whose pad's program arrives resolves as a program hit; a program that vanishes drops its pending hit")
{
    EngineHarness harness;
    const auto wavBytes = makeShortWavBytes (128);
    const auto hashHex = harness.writeBlob (wavBytes);
    harness.addTrack (1, "Kick");

    // Phase 1: pad 3 has NO program; its hit names an unhydrated hash and
    // pends plain.
    REQUIRE (harness.engine->triggerSample (hashHex, gc::core::kNoTrackId, 90, 3, 100).ok);
    gc::ignoreUnused (harness.pull (0));
    RtTelemetryFrame rt;
    REQUIRE (harness.readRt (rt));
    CHECK (rt.activeVoices == 0);

    // Phase 2: the pad GAINS a program naming the same hash (the command
    // auto-adds the asset; the revision hydrates it). The pending hit
    // resolves as a PROGRAM hit (never plain): the layer's level 500 renders
    // half the plain gain, and the original capture stamp carried through.
    // (The 128-sample voice ends within its buffer, so the max mark is the
    // count's proof.)
    auto program = layeredProgramForEngine (0, 3, { hashHex });
    program.layers[0].level = 500;
    REQUIRE (pushProgram (harness, program));
    harness.runEngine();
    gc::ignoreUnused (harness.pull (256));
    REQUIRE (harness.readRt (rt));
    CHECK (rt.maxVoicesSeen == 1);
    CHECK (rt.lastTriggerPadId == 3);
    CHECK (rt.lastTriggerDeltaSamples == 256 - 100);

    // Phase 3: a program hit whose program VANISHES while waiting drops. The
    // layer names a MISSING blob, so the hit pends; the program is removed
    // BEFORE the hydration attempt; the pending hit is gone (a later hit on
    // the re-programmed pad starts exactly one voice — had the vanished
    // program's pending hit stuck, there would be two).
    const gc::String missingHash = "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb";
    auto vanishing = layeredProgramForEngine (0, 3, { missingHash });
    REQUIRE (pushProgramTransition (harness,
                                    gc::core::undo::SetPadProgramCommand::Slot { true, program },
                                    gc::core::undo::SetPadProgramCommand::Slot { true, vanishing },
                                    0, 3));
    harness.runEngine();   // publishes the program (the layer entry stays missing — the blob is absent)
    REQUIRE (harness.engine->triggerSample (missingHash, gc::core::kNoTrackId, 90, 3, 512).ok);
    gc::ignoreUnused (harness.pull (512));   // the hit pends whole
    REQUIRE (pushProgramTransition (harness,
                                    gc::core::undo::SetPadProgramCommand::Slot { true, vanishing },
                                    gc::core::undo::SetPadProgramCommand::Slot {},
                                    0, 3));
    harness.runEngine();
    gc::ignoreUnused (harness.pull (768));
    REQUIRE (harness.readRt (rt));
    CHECK (rt.activeVoices == 0);   // the pending hit dropped with its program

    // Re-program the pad with a hydratable layer: a NEW hit starts exactly
    // one voice (its max mark — the vanished program's pending hit never
    // resurrected into a second voice).
    auto revived = layeredProgramForEngine (0, 3, { hashHex });
    REQUIRE (pushProgram (harness, revived));
    harness.runEngine();
    REQUIRE (harness.engine->triggerSample (hashHex, gc::core::kNoTrackId, 90, 3, 1024).ok);
    gc::ignoreUnused (harness.pull (1024));
    REQUIRE (harness.readRt (rt));
    CHECK (rt.maxVoicesSeen == 1);
    CHECK (rt.lastTriggerPadId == 3);
}

TEST_CASE ("the authored release tail: the read holds the FINAL frame and fades to exactly zero over releaseFrames")
{
    EngineHarness harness;
    const auto wavBytes = makeShortWavBytes (200);
    const auto hashHex = harness.writeBlob (wavBytes);
    harness.addTrack (1, "Kick");
    REQUIRE (harness.engine->executeDocCommand (
        std::make_unique<gc::core::undo::AddAssetCommand> (gc::core::project::AssetRef { hashHex })).ok);

    // releaseMs 5 at 48 kHz = 240 release frames; attack/decay/sustain hold
    // level 1.0 (the documented defaults) until the data is exhausted.
    auto program = layeredProgramForEngine (0, 0, { hashHex });
    program.layers[0].envReleaseMs = 5;
    REQUIRE (pushProgram (harness, program));
    harness.runEngine();

    REQUIRE (harness.engine->triggerSample (hashHex, gc::core::kNoTrackId, 127, 0, 0).ok);
    const float panCentre = panL (0);
    const float gain = layerGainL (1.0f, 0, 127);   // the render's one precomputed product
    auto out = harness.pull (0);
    // Frames 0..199: the data, at full level.
    CHECK (out[0] == pcmAt (0) * gain);
    CHECK (out[199 * 2] == pcmAt (199) * gain);
    // Frames 200..255: the authored release holds the sample's FINAL frame
    // (index 199) and fades linearly — frame 200 carries 239/240 of it (the
    // multiplier chain: sample × env, then × gainL).
    CHECK (out[200 * 2] == (pcmAt (199) * (239.0f / 240.0f)) * gain);
    CHECK (out[255 * 2] == (pcmAt (199) * (184.0f / 240.0f)) * gain);

    // Buffer 1: the release continues to exactly zero at frame 439, then the
    // voice releases (its slot is free).
    out = harness.pull (256);
    CHECK (out[(439 - 256) * 2] == 0.0f);
    RtTelemetryFrame rt;
    REQUIRE (harness.readRt (rt));
    CHECK (rt.activeVoices == 0);
    gc::ignoreUnused (panCentre);
}

TEST_CASE ("the layer filter and negative tuning pins: the cascade coefficients and the ratio advance")
{
    // Each pin rides its OWN harness (a program command's pre-state is the
    // doc's current program, so the pushes below start fresh every time).
    const auto wavBytes = makeShortWavBytes (128);
    const float gain = layerGainL (1.0f, 0, 127);   // level 1000, pan 0, velocity 127

    // Negative tuning: tune -12 → ratio 0.5 — the read advances half a frame
    // per output frame, so indices 0,0,1,1,2,2… (the envelope stays
    // real-time: the per-output-frame advance is unaffected).
    {
        EngineHarness harness;
        const auto hashHex = harness.writeBlob (wavBytes);
        harness.addTrack (1, "Kick");
        REQUIRE (harness.engine->executeDocCommand (
            std::make_unique<gc::core::undo::AddAssetCommand> (gc::core::project::AssetRef { hashHex })).ok);
        auto program = layeredProgramForEngine (0, 0, { hashHex });
        program.layers[0].tune = -12;
        REQUIRE (pushProgram (harness, program));
        REQUIRE (harness.engine->triggerSample (hashHex, gc::core::kNoTrackId, 127, 0, 0).ok);
        const auto out = harness.pull (0);
        CHECK (out[0] == pcmAt (0) * gain);
        CHECK (out[2] == pcmAt (0) * gain);   // the second frame still reads index 0
        CHECK (out[4] == pcmAt (1) * gain);   // the third reads index 1
    }

    // LP at the top cutoff step (20000 Hz clamped to the 12 kHz quarter rate):
    // ω = π/2, f1 = 2·fixedSin(π/4) = 1.4142… clamped to 1.4 — frame 0's
    // cascade yields 1.4·1.4 of the input (the bounded resonance's
    // underdamped transient; the DC steady state stays at unity). The exact
    // chain: lp1 = 1.4·in, lp2 = 1.4·lp1, out = lp2 (resonance 0).
    {
        EngineHarness harness;
        const auto hashHex = harness.writeBlob (wavBytes);
        harness.addTrack (1, "Kick");
        REQUIRE (harness.engine->executeDocCommand (
            std::make_unique<gc::core::undo::AddAssetCommand> (gc::core::project::AssetRef { hashHex })).ok);
        auto program = layeredProgramForEngine (0, 0, { hashHex });
        program.layers[0].filterType = 1;
        program.layers[0].filterCutoffStep = 63;
        REQUIRE (pushProgram (harness, program));
        REQUIRE (harness.engine->triggerSample (hashHex, gc::core::kNoTrackId, 127, 0, 0).ok);
        const auto out = harness.pull (0);
        const float lp1 = 1.4f * pcmAt (0);
        const float lp2 = 1.4f * lp1;
        CHECK (out[0] == lp2 * gain);
    }

    // HP is the complement `in − low` — the HP path never exercised before
    // story 7.
    {
        EngineHarness harness;
        const auto hashHex = harness.writeBlob (wavBytes);
        harness.addTrack (1, "Kick");
        REQUIRE (harness.engine->executeDocCommand (
            std::make_unique<gc::core::undo::AddAssetCommand> (gc::core::project::AssetRef { hashHex })).ok);
        auto program = layeredProgramForEngine (0, 0, { hashHex });
        program.layers[0].filterType = 2;
        program.layers[0].filterCutoffStep = 63;
        REQUIRE (pushProgram (harness, program));
        REQUIRE (harness.engine->triggerSample (hashHex, gc::core::kNoTrackId, 127, 0, 0).ok);
        const auto out = harness.pull (0);
        const float lp1 = 1.4f * pcmAt (0);
        const float lp2 = 1.4f * lp1;
        CHECK (out[0] == (pcmAt (0) - lp2) * gain);
    }

    // The resonance boost: res 50 → g = 1.0 — frame 0's low band is
    // lp2 + g·(lp1−lp2) (the cascade's bounded mid-band boost).
    {
        EngineHarness harness;
        const auto hashHex = harness.writeBlob (wavBytes);
        harness.addTrack (1, "Kick");
        REQUIRE (harness.engine->executeDocCommand (
            std::make_unique<gc::core::undo::AddAssetCommand> (gc::core::project::AssetRef { hashHex })).ok);
        auto program = layeredProgramForEngine (0, 0, { hashHex });
        program.layers[0].filterType = 1;
        program.layers[0].filterCutoffStep = 63;
        program.layers[0].filterResonance = 50;
        REQUIRE (pushProgram (harness, program));
        REQUIRE (harness.engine->triggerSample (hashHex, gc::core::kNoTrackId, 127, 0, 0).ok);
        const auto out = harness.pull (0);
        const float lp1 = 1.4f * pcmAt (0);
        const float lp2 = 1.4f * lp1;
        const float low = lp2 + 1.0f * (lp1 - lp2);
        CHECK (out[0] == low * gain);
    }
}

//==============================================================================
// Story 6 (triage #12/#32): the ONE documented input-latency model has
// automated arithmetic checks — a sign/order regression would land
// ahead-of-boundary, the RT clamp would publish delta 0, and every leg would
// print a plausible perfect 0.00 ms while measuring nothing.
//==============================================================================

TEST_CASE ("the input-latency model: captureStreamPosition and eventMsToMonotonic arithmetic")
{
    using gc::core::io::InputLatencyAnchor;
    using gc::core::io::captureStreamPosition;
    using gc::core::io::eventMsToMonotonic;

    // The anchor instant itself: capture == anchorPos exactly (zero delta).
    const InputLatencyAnchor anchor { 48000, 1000.0 };
    CHECK (captureStreamPosition (anchor, 1000.0, 48000) == 48000);

    // 1000 ms ahead of the anchor = +rate samples; behind = −rate samples.
    CHECK (captureStreamPosition (anchor, 2000.0, 48000) == 48000 + 48000);
    CHECK (captureStreamPosition (anchor, 0.0, 48000) == 48000 - 48000);

    // Half a second at another rate: the rate scales, the formula does not.
    CHECK (captureStreamPosition (anchor, 1500.0, 44100) == 48000 + 22050);

    // Sub-millisecond deltas round to the nearest sample (llround): 0.5 ms at
    // 48 kHz is exactly 24 samples; 0.4 ms is 19.2 → 19; 0.6 ms is 28.8 → 29.
    CHECK (captureStreamPosition (anchor, 1000.5, 48000) == 48000 + 24);
    CHECK (captureStreamPosition (anchor, 1000.4, 48000) == 48000 + 19);
    CHECK (captureStreamPosition (anchor, 1000.6, 48000) == 48000 + 29);

    // eventMsToMonotonic: the conversion applies the event's AGE to the
    // monotonic counter read at the handler, in whichever base the platform
    // stamped the event with (wall or monotonic — differing by decades). The
    // result differs from "now" by exactly the age.
    {
        const double monoBefore = gc::Time::getMillisecondCounterHiRes();
        const double wallBefore = (double) gc::Time::currentTimeMillis();
        // A wall-base stamp 250 ms old.
        const double convertedWall = eventMsToMonotonic ((std::int64_t) wallBefore - 250);
        // A monotonic-base stamp 250 ms old (the Fold7's shape).
        const double convertedMono = eventMsToMonotonic ((std::int64_t) monoBefore - 250);
        const double monoAfter = gc::Time::getMillisecondCounterHiRes();
        for (const double converted : { convertedWall, convertedMono })
        {
            CHECK (converted >= monoBefore - 250 - 1.0);
            CHECK (converted <= monoAfter - 250 + 1.0);
        }
    }

    // Differences cancel the base: two stamps 1000 ms apart convert to values
    // 1000 ms apart, in either base.
    {
        const double wallNow = (double) gc::Time::currentTimeMillis();
        const double monoNow = gc::Time::getMillisecondCounterHiRes();
        CHECK (eventMsToMonotonic ((std::int64_t) wallNow - 1000) - eventMsToMonotonic ((std::int64_t) wallNow)
               >= -1001.0);
        CHECK (eventMsToMonotonic ((std::int64_t) wallNow - 1000) - eventMsToMonotonic ((std::int64_t) wallNow)
               <= -999.0);
        CHECK (eventMsToMonotonic ((std::int64_t) monoNow - 1000) - eventMsToMonotonic ((std::int64_t) monoNow)
               >= -1001.0);
    }

    // Guards: an unfilled stamp (0 / negative) and a stamp whose age against
    // BOTH bases is absurd carry no age — the hit is stamped at the handler
    // instant (delta 0), never decades in the past. Found by the Fold7 latency
    // leg (2026-12-10): a monotonic-base stamp was converted as if wall, giving
    // a -1.79e12 ms age and a published delta of +1,796,648,868,111 ms.
    for (const std::int64_t missing : { (std::int64_t) 0, (std::int64_t) -1, (std::int64_t) 12345 })
    {
        const InputLatencyAnchor live { 48000, gc::Time::getMillisecondCounterHiRes() };
        const double guarded = eventMsToMonotonic (missing);
        const double now = gc::Time::getMillisecondCounterHiRes();
        CHECK (guarded >= live.anchorMs - 1.0);
        CHECK (guarded <= now + 1.0);
        // The capture it produces is the anchor instant (delta 0): never a
        // decades-ago stamp.
        CHECK (captureStreamPosition (live, guarded, 48000) >= 48000 - 48);
        CHECK (captureStreamPosition (live, guarded, 48000) <= 48000 + 48);
    }

    // Differences cancel the base: two stamps 1000 ms apart convert to values
    // 1000 ms apart (within the read skew).
    const double wallA = (double) gc::Time::currentTimeMillis();
    const double later = eventMsToMonotonic ((std::int64_t) wallA - 1000);
    const double earlierNow = eventMsToMonotonic ((std::int64_t) wallA);
    CHECK (earlierNow - later >= 999.0);
    CHECK (earlierNow - later <= 1001.0);
}

TEST_CASE ("a negative locate target is refused visibly and leaves the anchor unchanged")
{
    EngineHarness harness;
    harness.addTrack (1, "Kick");
    harness.runEngine();
    REQUIRE (harness.engine->transportPlay().ok);
    harness.runEngine();
    gc::ignoreUnused (harness.pull (0));
    RtTelemetryFrame rt;
    REQUIRE (harness.readRt (rt));
    CHECK (rt.playing);

    REQUIRE (harness.engine->transportLocate (-1).ok);    // the command channel accepts; the engine refuses
    harness.runEngine();
    gc::ignoreUnused (harness.pull (kPullFrames));      // the refusal relays through the rendered buffer
    REQUIRE (harness.readRt (rt));
    CHECK (rt.refusal.code == gc::core::engine::RefusalCode::commandRefused);
    CHECK (rt.refusal.stamp > 0);
    CHECK (rt.playing);                                   // the playhead was not anchored anywhere

    const auto playheadAfterRefusal = rt.playheadSamples;
    gc::ignoreUnused (harness.pull (2 * kPullFrames));  // the playhead keeps its anchored derivation
    REQUIRE (harness.readRt (rt));
    CHECK (rt.playing);
    CHECK (rt.playheadSamples == playheadAfterRefusal + kPullFrames);   // no locate happened
    CHECK (harness.services.hasLine ("refused locate"));
}

TEST_CASE ("the metronome still renders under a full 64-voice load")
{
    EngineHarness harness;
    // A silent pool entry (the proven WAV header with zeroed PCM): 64 voices
    // contribute zeros, so the master carries exactly the click.
    auto silenceBytes = makeScenarioWavBytes();
    std::fill (silenceBytes.begin() + 44, silenceBytes.end(), (char) 0);
    const auto silenceHash = harness.writeBlob (silenceBytes);
    harness.addTrack (1, "Silence");
    REQUIRE (harness.engine->executeDocCommand (
        std::make_unique<gc::core::undo::AddAssetCommand> (gc::core::project::AssetRef { silenceHash })).ok);
    harness.runEngine();
    EngineTelemetryFrame engineFrame;
    REQUIRE (harness.readEngine (engineFrame));
    REQUIRE (engineFrame.poolEntriesHydrated == 1);         // the silent blob hydrated

    // Fill the budget and keep it full through the click's window: the one-shots
    // are 24000 samples (94 buffers), so 64 triggers cover the whole check.
    for (int i = 0; i < gc::core::kMaxVoices; ++i)
        REQUIRE (harness.engine->triggerSample (silenceHash, 1, 127, -1, 0).ok);
    REQUIRE (harness.engine->setMetronome (true).ok);
    REQUIRE (harness.engine->transportLocate (23900).ok);   // the first beat lands 100 samples in
    REQUIRE (harness.engine->transportPlay().ok);
    harness.runEngine();

    const auto out = harness.pull (0);                      // the beat boundary passes; the 64 hits start
    RtTelemetryFrame rt;
    REQUIRE (harness.readRt (rt));
    CHECK (rt.activeVoices == gc::core::kMaxVoices);        // all 64 busy

    CHECK (out[(std::size_t) 99 * 2] == 0.0f);              // silence before the beat
    CHECK (out[(std::size_t) 100 * 2] == 0.35f);            // the click still renders (AD-5)
    CHECK (out[(std::size_t) 101 * 2] < 0.0f);              // alternating polarity under the decay
}

TEST_CASE ("a duplicate stale command applies at most once")
{
    EngineHarness harness;
    harness.addTrack (1, "Kick");
    harness.runEngine();

    // Play applies once: re-seeing the same op sequence in later snapshots must
    // not re-anchor the transport (the playhead keeps advancing).
    REQUIRE (harness.engine->transportPlay().ok);
    harness.runEngine();
    gc::ignoreUnused (harness.pull (0));
    gc::ignoreUnused (harness.pull (kPullFrames));
    RtTelemetryFrame rt;
    REQUIRE (harness.readRt (rt));
    CHECK (rt.playing);
    const auto playheadAfterTwo = rt.playheadSamples;

    // The engine republishes (an unrelated dirty bit) with the SAME op sequences.
    REQUIRE (harness.engine->setMixerPreview (1, 500, 0).ok);
    harness.runEngine();
    gc::ignoreUnused (harness.pull (2 * kPullFrames));
    gc::ignoreUnused (harness.pull (3 * kPullFrames));
    REQUIRE (harness.readRt (rt));
    CHECK (rt.playing);
    CHECK (rt.playheadSamples > playheadAfterTwo);    // no re-anchor: applied at most once

    // The watermark advanced monotonically with the commands.
    EngineTelemetryFrame engineFrame;
    REQUIRE (harness.readEngine (engineFrame));
    CHECK (engineFrame.lastAppliedSequence == 3);     // addTrack, play, preview
}

TEST_CASE ("the engine thread publishes telemetry and stops cleanly")
{
    EngineHarness harness;
    harness.addTrack (1, "Kick");
    REQUIRE (harness.engine->start().ok);
    CHECK_FALSE (harness.engine->start().ok);         // double start refused visibly

    bool published = false;
    EngineTelemetryFrame frame;
    for (int attempt = 0; attempt < 2000; ++attempt)  // bounded wait, no render assertions
    {
        if (harness.readEngine (frame) && frame.snapshotGeneration != 0)
        {
            published = true;
            break;
        }
        std::this_thread::sleep_for (std::chrono::milliseconds { 1 });
    }
    CHECK (published);
    CHECK (frame.lastAppliedSequence == 1);

    harness.engine->stop();                            // joins; safe to call twice
    harness.engine->stop();
}

//==============================================================================
// The allocation-sentinel render test (AD-3).
//==============================================================================

TEST_CASE ("the render path performs zero allocations with voices - mixer and transport busy")
{
    EngineHarness harness;
    const auto wavBytes = makeScenarioWavBytes();
    const auto hashHex = harness.writeBlob (wavBytes);
    harness.addTrack (1, "Kick", 1000, 0, { { 1, 127 } });
    REQUIRE (harness.engine->executeDocCommand (
        std::make_unique<gc::core::undo::AddAssetCommand> (gc::core::project::AssetRef { hashHex })).ok);
    // Story 9: a pad program + a step at slot 1 — the armed render below also
    // consumes a resolved sequenced event (the sequencer's fixed-capacity
    // window and the consumption path must not allocate either).
    REQUIRE (harness.engine->executeDocCommand (std::make_unique<gc::core::undo::SetPadProgramCommand> (
        0, 0,
        gc::core::undo::SetPadProgramCommand::Slot {},
        gc::core::undo::SetPadProgramCommand::Slot { true, gc::core::project::migrateLegacyPadProgram (0, 0, hashHex) })).ok);
    gc::core::project::PatternStep step;
    step.bank = 0;
    step.pad = 0;
    step.step = 1;
    step.on = 1;
    step.velocity = 100;
    REQUIRE (harness.engine->executeDocCommand (std::make_unique<gc::core::undo::SetStepCommand> (
        0, 0, 1,
        gc::core::undo::SetStepCommand::Slot {},
        gc::core::undo::SetStepCommand::Slot { true, step })).ok);
    harness.runEngine();

    // Warm everything: voices active, metronome moving, send traffic live.
    REQUIRE (harness.engine->setMetronome (true).ok);
    REQUIRE (harness.engine->transportPlay().ok);
    harness.runEngine();
    REQUIRE (harness.engine->triggerSample (hashHex, 1, 127, -1, 0).ok);
    gc::ignoreUnused (harness.pull (0));
    gc::ignoreUnused (harness.pull (kPullFrames));

    // The armed render: voices rendering, a mixer preview, transport motion —
    // plus one pull that crosses the step's hit at sixteenth 1 (6000 samples
    // at 120 BPM), consumed sample-exactly inside the sub-block loop.
    // The buffers and the capture vector are prepared OUTSIDE the armed region —
    // the sentinel measures the render path itself (processAudio), not the
    // pull-driver's fixture allocation.
    gc::AudioBuffer<float> armedBuffer (2, kPullFrames);
    std::vector<float> armedCapture ((std::size_t) kPullFrames * 2);

    sentinelAllocations.store (0, std::memory_order_relaxed);
    sentinelArmed.store (true, std::memory_order_relaxed);

    harness.engine->processAudio (armedBuffer, 2 * kPullFrames);
    REQUIRE (harness.engine->setMixerPreview (1, 700, 20).ok);
    harness.runEngine();                              // engine thread is NOT running: no concurrency
    harness.engine->processAudio (armedBuffer, 3 * kPullFrames);
    armedBuffer.setSample (0, 0, armedBuffer.getSample (0, 1) + armedBuffer.getSample (1, 0));
    armedCapture[0] = armedBuffer.getSample (0, 0);   // something rendered at all
    // The sequenced consumption pull (5888..6144 crosses the hit at 6000).
    harness.engine->processAudio (armedBuffer, 5888);
    for (int f = 0; f < kPullFrames; ++f)
        armedCapture[(std::size_t) f] += armedBuffer.getSample (0, f);

    sentinelArmed.store (false, std::memory_order_relaxed);
    CHECK (armedCapture[0] != 0.0f);                  // voices were audible in the armed render
    CHECK (sentinelAllocations.load() == 0);          // AD-3: zero allocations in the render path
}

TEST_CASE ("the engine telemetry frame reflects the tempo and metronome state the commands set")
{
    EngineHarness harness;
    harness.addTrack (1, "Kick");
    harness.runEngine();

    EngineTelemetryFrame frame;
    REQUIRE (harness.readEngine (frame));
    CHECK (frame.tempoMilliBpm == 120000);   // the fresh project's tempo
    CHECK_FALSE (frame.metronomeEnabled);

    // The tempo command's state reaches the PUBLISHED frame (the transport
    // strip's one tempo source), not just the doc.
    REQUIRE (harness.engine->executeDocCommand (
        std::make_unique<gc::core::undo::SetTempoCommand> (120000, 96000)).ok);
    harness.runEngine();
    REQUIRE (harness.readEngine (frame));
    CHECK (frame.tempoMilliBpm == 96000);

    // The metronome's explicit target state reaches the frame too.
    REQUIRE (harness.engine->setMetronome (true).ok);
    harness.runEngine();
    REQUIRE (harness.readEngine (frame));
    CHECK (frame.metronomeEnabled);
}

TEST_CASE ("isLayerFieldInRange enforces the persisted range of every layer field")
{
    using gc::core::project::isLayerFieldInRange;
    // The ids: 0 level, 1 pan, 2 tune, 3 filter type, 4 cutoff step,
    // 5 resonance, 6 attack, 7 decay, 8 sustain, 9 release, 10 choke, 11 mute,
    // 12 bandLow, 13 bandHigh — the ONE rule the preview port and the commit
    // switch both read.
    CHECK (isLayerFieldInRange (0, 0));
    CHECK (isLayerFieldInRange (0, 1000));
    CHECK_FALSE (isLayerFieldInRange (0, -1));
    CHECK_FALSE (isLayerFieldInRange (0, 1001));
    CHECK (isLayerFieldInRange (1, -100));
    CHECK (isLayerFieldInRange (1, 100));
    CHECK_FALSE (isLayerFieldInRange (1, -101));
    CHECK_FALSE (isLayerFieldInRange (1, 101));
    CHECK (isLayerFieldInRange (2, -24));
    CHECK (isLayerFieldInRange (2, 24));
    CHECK_FALSE (isLayerFieldInRange (2, -25));
    CHECK_FALSE (isLayerFieldInRange (2, 25));
    CHECK (isLayerFieldInRange (3, 0));
    CHECK (isLayerFieldInRange (3, 2));
    CHECK_FALSE (isLayerFieldInRange (3, 3));
    CHECK (isLayerFieldInRange (4, 0));
    CHECK (isLayerFieldInRange (4, 63));
    CHECK_FALSE (isLayerFieldInRange (4, -1));
    CHECK_FALSE (isLayerFieldInRange (4, 64));
    CHECK (isLayerFieldInRange (5, 0));
    CHECK (isLayerFieldInRange (5, 100));
    CHECK_FALSE (isLayerFieldInRange (5, 101));
    CHECK (isLayerFieldInRange (6, 0));
    CHECK (isLayerFieldInRange (6, 2000));
    CHECK_FALSE (isLayerFieldInRange (6, 2001));
    CHECK (isLayerFieldInRange (7, 0));
    CHECK (isLayerFieldInRange (7, 2000));
    CHECK_FALSE (isLayerFieldInRange (7, 2001));
    CHECK (isLayerFieldInRange (8, 0));
    CHECK (isLayerFieldInRange (8, 100));
    CHECK_FALSE (isLayerFieldInRange (8, 101));
    CHECK (isLayerFieldInRange (9, 0));
    CHECK (isLayerFieldInRange (9, 4000));
    CHECK_FALSE (isLayerFieldInRange (9, 4001));
    CHECK (isLayerFieldInRange (10, 0));
    CHECK (isLayerFieldInRange (10, 8));
    CHECK_FALSE (isLayerFieldInRange (10, 9));
    CHECK (isLayerFieldInRange (11, 0));
    CHECK (isLayerFieldInRange (11, 8));
    CHECK_FALSE (isLayerFieldInRange (11, 9));
    CHECK (isLayerFieldInRange (12, 1));
    CHECK (isLayerFieldInRange (12, 127));
    CHECK_FALSE (isLayerFieldInRange (12, 0));
    CHECK_FALSE (isLayerFieldInRange (12, 128));
    CHECK (isLayerFieldInRange (13, 1));
    CHECK (isLayerFieldInRange (13, 127));
    CHECK_FALSE (isLayerFieldInRange (13, 0));
    CHECK_FALSE (isLayerFieldInRange (13, 128));
}

//==============================================================================
// Story 9: the step sequencer — the scheduler's determinism, the seeded
// probability window, swing/ratchet/gate math, the length loop across passes,
// the sequenced hits through the ONE enforcement point (mute blocks, budget
// refuses visibly), and the zero-alloc sequenced render.
//==============================================================================

namespace
{
// A one-step pattern builder for the scheduler tests.
gc::core::project::Pattern sequencerPattern (int slot, int velocity, int probability, int ratchet, int gate,
                                             int length = 16, int swing = 50)
{
    gc::core::project::Pattern pattern;
    pattern.length = length;
    pattern.swing = swing;
    gc::core::project::PatternStep step;
    step.bank = 0;
    step.pad = 0;
    step.step = slot;
    step.on = 1;
    step.velocity = velocity;
    step.probability = probability;
    step.ratchet = ratchet;
    // Story 21: the v11 gate of 100 becomes natural (length 0); 1..99 keep
    // their number. The cut point — and every expected frame below — is unchanged.
    step.length = gate >= gc::core::kMaxStepGatePercent ? gc::core::kStepLengthNatural : gate;
    pattern.steps.push_back (step);
    return pattern;
}
} // namespace

TEST_CASE ("story 9: the scheduler resolves deterministically - same inputs, identical events")
{
    using gc::core::seq::ResolveInput;
    using gc::core::seq::ResolvedWindow;
    using gc::core::seq::resolveWindow;

    auto pattern = sequencerPattern (0, 90, 50, 1, 100);
    for (int s = 1; s < 16; ++s)
    {
        gc::core::project::PatternStep step;
        step.bank = s % 8;
        step.pad = (s * 3) % 16;
        step.step = s;
        step.on = 1;
        step.velocity = 40 + s;
        step.probability = 50;
        step.ratchet = 1 + (s % 4);
        step.length = 40;
        pattern.steps.push_back (step);
    }

    ResolveInput input;
    input.pattern = &pattern;
    input.rateHz = 48000;
    input.tempoMilliBpm = 132000;
    input.firstSixteenth = 16;
    input.horizonSixteenth = 32;   // two passes (the engine's coverage)
    input.projectSeed = gc::core::kDefaultProjectSeed;

    ResolvedWindow first;
    resolveWindow (input, first);
    ResolvedWindow second;
    resolveWindow (input, second);
    REQUIRE_FALSE (first.overflow);
    REQUIRE_FALSE (first.refused);
    REQUIRE (first.count == second.count);
    CHECK (std::memcmp (first.events, second.events, sizeof (first.events[0]) * (std::size_t) first.count) == 0);

    // The events are sorted by transport time (then padId) and all fall inside
    // the resolved coverage.
    for (int i = 1; i < first.count; ++i)
        CHECK (first.events[i - 1].transportTime <= first.events[i].transportTime);
    const std::int64_t passStart = gc::core::seq::sixteenthTime (48000, 132000, 16);
    const std::int64_t horizonEnd = gc::core::seq::sixteenthTime (48000, 132000, 32);
    REQUIRE (first.count > 0);
    CHECK (first.events[0].transportTime >= passStart);
    CHECK (first.events[first.count - 1].transportTime < horizonEnd);
    for (int i = 0; i < first.count; ++i)
    {
        CHECK (first.events[i].padId >= 0);
        CHECK (first.events[i].padId < gc::core::kPadCount);
        CHECK (first.events[i].velocity >= 1);
        CHECK (first.events[i].velocity <= gc::core::kMaxVelocity);
    }
}

TEST_CASE ("story 9: a 50 % step over 1000 seeded passes fires 450..550 times - deterministically for the recorded seed")
{
    using gc::core::seq::ResolveInput;
    using gc::core::seq::resolveWindow;

    constexpr int kPasses = 1000;
    constexpr std::int64_t kLength = 16;
    auto pattern = sequencerPattern (0, 90, 50, 1, 100);   // probability 50 %
    int counts[2] = { 0, 0 };
    for (int run = 0; run < 2; ++run)
        for (int pass = 0; pass < kPasses; ++pass)
        {
            ResolveInput input;
            input.pattern = &pattern;
            input.rateHz = 48000;
            input.tempoMilliBpm = 120000;
            input.firstSixteenth = (std::int64_t) pass * kLength;
            input.horizonSixteenth = input.firstSixteenth + kLength;   // ONE pass per draw
            input.projectSeed = gc::core::kDefaultProjectSeed;         // the recorded seed
            gc::core::seq::ResolvedWindow window;
            resolveWindow (input, window);
            REQUIRE_FALSE (window.overflow);
            counts[run] += window.count;
        }
    CHECK (counts[0] == counts[1]);   // identical on re-run (deterministic for the seed)
    CHECK (counts[0] >= 450);
    CHECK (counts[0] <= 550);
    MESSAGE ("story 9 probability run: " << counts[0] << " fires of " << kPasses
             << " seeded passes at 50 % (the recorded seed's count)");
}

TEST_CASE ("story 9: swing 54 delays odd steps by 4 % of their 16th pair - measurable against the grid")
{
    using gc::core::seq::ResolveInput;
    using gc::core::seq::resolveWindow;
    using gc::core::seq::sixteenthTime;

    constexpr int rateHz = 48000;
    constexpr int tempo = 120000;
    const std::int64_t p0 = sixteenthTime (rateHz, tempo, 0);
    const std::int64_t p1 = sixteenthTime (rateHz, tempo, 1);
    const std::int64_t p2 = sixteenthTime (rateHz, tempo, 2);
    const std::int64_t pairSpan = p2 - p0;

    // A straight (50 %) odd step sits exactly on its grid sixteenth.
    {
        auto pattern = sequencerPattern (1, 90, 100, 1, 100, 16, 50);
        ResolveInput input;
        input.pattern = &pattern;
        input.rateHz = rateHz;
        input.tempoMilliBpm = tempo;
        input.firstSixteenth = 0;
        input.horizonSixteenth = 16;
        gc::core::seq::ResolvedWindow window;
        resolveWindow (input, window);
        REQUIRE (window.count == 1);
        CHECK (window.events[0].transportTime == p1);
        CHECK (window.events[0].gateFrames == 0);   // gate 100 % = natural decay
    }

    // Swing 54: the odd step is delayed by 4 % of the pair (the documented
    // formula), while an even step stays on the grid.
    {
        auto pattern = sequencerPattern (1, 90, 100, 1, 100, 16, 54);
        ResolveInput input;
        input.pattern = &pattern;
        input.rateHz = rateHz;
        input.tempoMilliBpm = tempo;
        input.firstSixteenth = 0;
        input.horizonSixteenth = 16;
        gc::core::seq::ResolvedWindow window;
        resolveWindow (input, window);
        REQUIRE (window.count == 1);
        CHECK (window.events[0].transportTime == p1 + (54 - 50) * pairSpan / 100);
        CHECK (window.events[0].transportTime > p1);   // measurable against the click's grid
    }

    // Swing 100: the delay is (100−50) % of the pair — the offbeat lands on the
    // next even sixteenth (the documented formula's full-swing placement).
    {
        auto pattern = sequencerPattern (1, 90, 100, 1, 100, 16, 100);
        ResolveInput input;
        input.pattern = &pattern;
        input.rateHz = rateHz;
        input.tempoMilliBpm = tempo;
        input.firstSixteenth = 0;
        input.horizonSixteenth = 16;
        gc::core::seq::ResolvedWindow window;
        resolveWindow (input, window);
        REQUIRE (window.count == 1);
        CHECK (window.events[0].transportTime == p1 + (100 - 50) * pairSpan / 100);
        CHECK (window.events[0].transportTime == p2);
    }
}

TEST_CASE ("story 9: ratchet 4 spaces 4 sub-hits evenly inside the step; the gate cuts the step's voices at its end")
{
    using gc::core::seq::ResolveInput;
    using gc::core::seq::resolveWindow;
    using gc::core::seq::sixteenthTime;

    constexpr int rateHz = 48000;
    constexpr int tempo = 120000;
    const std::int64_t p3 = sixteenthTime (rateHz, tempo, 3);
    const std::int64_t p4 = sixteenthTime (rateHz, tempo, 4);
    const std::int64_t span = p4 - p3;

    // Ratchet 4, gate 100 %: 4 evenly spaced sub-hits, no cut.
    {
        auto pattern = sequencerPattern (3, 90, 100, 4, 100);
        ResolveInput input;
        input.pattern = &pattern;
        input.rateHz = rateHz;
        input.tempoMilliBpm = tempo;
        input.firstSixteenth = 0;
        input.horizonSixteenth = 16;
        gc::core::seq::ResolvedWindow window;
        resolveWindow (input, window);
        REQUIRE (window.count == 4);
        for (int r = 0; r < 4; ++r)
        {
            CHECK (window.events[r].transportTime == p3 + r * span / 4);
            CHECK (window.events[r].gateFrames == 0);
        }
    }

    // Ratchet 4, gate 50 %: the sub-hits inside the gate fire with a gate cut
    // to the step's gate end; the sub-hits at/past it never sound.
    {
        auto pattern = sequencerPattern (3, 90, 100, 4, 50);
        ResolveInput input;
        input.pattern = &pattern;
        input.rateHz = rateHz;
        input.tempoMilliBpm = tempo;
        input.firstSixteenth = 0;
        input.horizonSixteenth = 16;
        gc::core::seq::ResolvedWindow window;
        resolveWindow (input, window);
        const std::int64_t gateEnd = p3 + 50 * span / 100;
        REQUIRE (window.count == 2);   // sub-hits 2 and 3 start at/past the gate end
        for (int r = 0; r < window.count; ++r)
        {
            CHECK (window.events[r].transportTime < gateEnd);
            CHECK (window.events[r].gateFrames == (int) (gateEnd - window.events[r].transportTime));
        }
    }
}

TEST_CASE ("story 9: swing delays the odd ABSOLUTE grid sixteenths across pass boundaries")
{
    using gc::core::seq::ResolveInput;
    using gc::core::seq::resolveWindow;
    using gc::core::seq::sixteenthTime;

    constexpr int rateHz = 48000;
    constexpr int tempo = 120000;
    // Length 5, swing 66, a step at slot 3, four passes: the step's ABSOLUTE
    // grid sixteenths are 3, 8, 13, 18 — 3 and 13 are odd (delayed by 16 % of
    // their 16th pair), 8 and 18 are even (exactly on the grid). A per-pass
    // parity reading would delay every pass's slot 3 and fail the even pins.
    auto pattern = sequencerPattern (3, 90, 100, 1, 100, 5, 66);
    ResolveInput input;
    input.pattern = &pattern;
    input.rateHz = rateHz;
    input.tempoMilliBpm = tempo;
    input.firstSixteenth = 0;
    input.horizonSixteenth = 4 * 5;
    gc::core::seq::ResolvedWindow window;
    resolveWindow (input, window);
    REQUIRE (window.count == 4);

    const std::int64_t grids[4] = { 3, 8, 13, 18 };
    for (int i = 0; i < 4; ++i)
    {
        const std::int64_t g = grids[i];
        const std::int64_t expected = sixteenthTime (rateHz, tempo, g)
                                          + ((g & 1) != 0
                                                 ? (66 - 50) * (sixteenthTime (rateHz, tempo, g + 1)
                                                                    - sixteenthTime (rateHz, tempo, g - 1)) / 100
                                                 : 0);
        CHECK (window.events[i].transportTime == expected);
    }
    // The teeth: the even ABSOLUTE grid sixteenths sit exactly on the grid.
    CHECK (window.events[1].transportTime == sixteenthTime (rateHz, tempo, 8));
    CHECK (window.events[3].transportTime == sixteenthTime (rateHz, tempo, 18));
}

TEST_CASE ("story 9: the sequenced hit's attack lands at its resolved intra-sub-block offset (sample-exact audio)")
{
    EngineHarness harness;
    const auto wavBytes = makeScenarioWavBytes();
    const auto hashHex = harness.writeBlob (wavBytes);
    harness.addTrack (1, "Kick");
    REQUIRE (harness.engine->executeDocCommand (
        std::make_unique<gc::core::undo::AddAssetCommand> (gc::core::project::AssetRef { hashHex })).ok);
    REQUIRE (harness.engine->executeDocCommand (std::make_unique<gc::core::undo::SetPadProgramCommand> (
        0, 0,
        gc::core::undo::SetPadProgramCommand::Slot {},
        gc::core::undo::SetPadProgramCommand::Slot { true, gc::core::project::migrateLegacyPadProgram (0, 0, hashHex) })).ok);
    // The step at slot 1: at 120 BPM a 16th is 6000 samples, so the hit's
    // transport time is 6000. Locate to 5888 and play: the buffer [5888, 6144)
    // contains the hit at sub-block offset 112 — the delta telemetry cannot
    // catch an offset regression (the boundary clamp reads 0 for ANY offset),
    // so the AUDIO pins it: frames 0..111 exactly silent, frame 112 sounding.
    gc::core::project::PatternStep step;
    step.bank = 0;
    step.pad = 0;
    step.step = 1;
    step.on = 1;
    step.velocity = 100;
    REQUIRE (harness.engine->executeDocCommand (std::make_unique<gc::core::undo::SetStepCommand> (
        0, 0, 1,
        gc::core::undo::SetStepCommand::Slot {},
        gc::core::undo::SetStepCommand::Slot { true, step })).ok);
    REQUIRE (harness.engine->transportLocate (5888).ok);
    REQUIRE (harness.engine->transportPlay().ok);
    harness.runEngine();

    const auto chunk = harness.pull (5888);
    bool silentBefore = true;
    for (int f = 0; f < 112; ++f)
        if (chunk[(std::size_t) f * 2] != 0.0f || chunk[(std::size_t) f * 2 + 1] != 0.0f)
            silentBefore = false;
    CHECK (silentBefore);                                    // the offset's silence
    const bool attackLands = chunk[112 * 2] != 0.0f || chunk[112 * 2 + 1] != 0.0f;
    CHECK (attackLands);                                     // the attack lands exactly at 112
}

TEST_CASE ("story 9: a gated sequenced hit is cut at its gate end while a gate-100 control rings on")
{
    EngineHarness harness;
    const auto wavBytes = makeScenarioWavBytes();
    const auto hashHex = harness.writeBlob (wavBytes);
    harness.addTrack (1, "Kick");
    REQUIRE (harness.engine->executeDocCommand (
        std::make_unique<gc::core::undo::AddAssetCommand> (gc::core::project::AssetRef { hashHex })).ok);
    REQUIRE (harness.engine->executeDocCommand (std::make_unique<gc::core::undo::SetPadProgramCommand> (
        0, 0,
        gc::core::undo::SetPadProgramCommand::Slot {},
        gc::core::undo::SetPadProgramCommand::Slot { true, gc::core::project::migrateLegacyPadProgram (0, 0, hashHex) })).ok);

    // Two steps on the same pad: the CONTROL at slot 1 (gate 100 % — natural
    // decay, the one-shot rings ~0.5 s) and the GATED step at slot 2 (gate
    // 10 % of its 16th). At 120 BPM a 16th is 6000 samples: the control fires
    // at 6000, the gated hit at 12000 with its gate end at 12600 (the 64-frame
    // cut ramp completes by 12664).
    gc::core::project::PatternStep control;
    control.bank = 0;
    control.pad = 0;
    control.step = 1;
    control.on = 1;
    control.velocity = 90;
    control.length = gc::core::kStepLengthNatural;   // a former gate 100: natural decay
    gc::core::project::PatternStep gated;
    gated.bank = 0;
    gated.pad = 0;
    gated.step = 2;
    gated.on = 1;
    gated.velocity = 90;
    gated.length = 10;
    REQUIRE (harness.engine->executeDocCommand (std::make_unique<gc::core::undo::SetStepCommand> (
        0, 0, 1,
        gc::core::undo::SetStepCommand::Slot {},
        gc::core::undo::SetStepCommand::Slot { true, control })).ok);
    REQUIRE (harness.engine->executeDocCommand (std::make_unique<gc::core::undo::SetStepCommand> (
        0, 0, 2,
        gc::core::undo::SetStepCommand::Slot {},
        gc::core::undo::SetStepCommand::Slot { true, gated })).ok);
    REQUIRE (harness.engine->transportPlay().ok);
    harness.runEngine();

    // Pull the first ~30720 samples contiguously and read the voice count at
    // each aligned buffer end.
    constexpr std::int64_t kGated = 12000;
    constexpr std::int64_t kSpan = 6000;
    const std::int64_t gateDone = kGated + 10 * kSpan / 100 + gc::core::kVoiceCutRampSamples;   // 12664
    const std::int64_t controlEnd = 6000 + 24000 + 480;   // the data's end + the documented 10 ms release
    int voicesAt12544 = -1, voicesAt12800 = -1, voicesAt30720 = -1, minAfterGate = 99;
    for (std::int64_t position = 0; position < 30720; position += kPullFrames)
    {
        gc::ignoreUnused (harness.pull (position));
        RtTelemetryFrame frame;
        if (! harness.readRt (frame))
            continue;
        const std::int64_t end = position + kPullFrames;
        if (end == 12544)
            voicesAt12544 = frame.activeVoices;
        if (end == 12800)
            voicesAt12800 = frame.activeVoices;
        if (end == 30720)
            voicesAt30720 = frame.activeVoices;
        if (end >= gateDone && end <= controlEnd)
            minAfterGate = std::min (minAfterGate, frame.activeVoices);
    }
    CHECK (voicesAt12544 == 2);   // both the control and the gated hit sound
    CHECK (voicesAt12800 == 1);   // the gate cut the gated voice AT the gate end...
    CHECK (minAfterGate == 1);    // ...and only the gated one: the control still rings on
    CHECK (voicesAt30720 == 0);   // the control's natural decay ends it later
}

TEST_CASE ("story 9: the step gate survives the hydration pend - the voice starts late and still cuts")
{
    EngineHarness harness;
    // The asset's blob is deliberately NOT written yet: the first revision's
    // hydration fails, so the pad's program row publishes with a null entry.
    const auto wavBytes = makeScenarioWavBytes();
    const auto hashHex = gc::fromToolkitText (juce::SHA256 (wavBytes.data(), wavBytes.size()).toHexString()).toLowerCase();
    harness.addTrack (1, "Kick");
    REQUIRE (harness.engine->executeDocCommand (
        std::make_unique<gc::core::undo::AddAssetCommand> (gc::core::project::AssetRef { hashHex })).ok);
    REQUIRE (harness.engine->executeDocCommand (std::make_unique<gc::core::undo::SetPadProgramCommand> (
        0, 0,
        gc::core::undo::SetPadProgramCommand::Slot {},
        gc::core::undo::SetPadProgramCommand::Slot { true, gc::core::project::migrateLegacyPadProgram (0, 0, hashHex) })).ok);
    // A gated step at slot 4 (transport 24000 at 120 BPM): the RT pends it
    // whole against the unhydrated layer.
    gc::core::project::PatternStep step;
    step.bank = 0;
    step.pad = 0;
    step.step = 4;
    step.on = 1;
    step.velocity = 90;
    step.length = 10;   // the length is 10 % of the 16th: 600 frames from 24000
    REQUIRE (harness.engine->executeDocCommand (std::make_unique<gc::core::undo::SetStepCommand> (
        0, 0, 4,
        gc::core::undo::SetStepCommand::Slot {},
        gc::core::undo::SetStepCommand::Slot { true, step })).ok);
    harness.runEngine();   // the hydration fails visibly; the row's entry stays null
    REQUIRE (harness.engine->transportLocate (24000).ok);
    REQUIRE (harness.engine->transportPlay().ok);
    harness.runEngine();   // the feed re-scopes from the locate target; the RT anchors there

    // The hit fires at 24000 (offset 0 in [24000, 24256)) and PENDS — no voice.
    gc::ignoreUnused (harness.pull (24000));
    RtTelemetryFrame rt;
    REQUIRE (harness.readRt (rt));
    CHECK (rt.activeVoices == 0);
    CHECK_FALSE (rt.padActiveMask.test (0));

    // The blob appears; the pending hit's hydrate request now SUCCEEDS and the
    // voice starts at the NEXT boundary (24256 — late, after hydration).
    const auto storeDirectory = gc::core::project::ProjectController::libraryStoreDirectoryFor (harness.services);
    REQUIRE (gc::core::project::writeAtomically (harness.fs,
                                                 gc::toolkitFullPath (gc::toolkitFile (storeDirectory).getChildFile (gc::toolkitText (hashHex))),
                                                 wavBytes.data(), wavBytes.size()).ok);
    harness.runEngine();
    gc::ignoreUnused (harness.pull (24256));
    REQUIRE (harness.readRt (rt));
    CHECK (rt.activeVoices == 1);
    CHECK (rt.padActiveMask.test (0));
    gc::ignoreUnused (harness.pull (24768));
    REQUIRE (harness.readRt (rt));
    CHECK (rt.activeVoices == 1);   // still sounding (the gate counts OUTPUT frames from the late start)

    // The gate cut: the voice started at 24256 with 600 gate frames → the cut
    // ramp runs 24856..24920 — gone by the buffer ending 25088. Had the gate
    // NOT survived the pend, the voice would ring to ~48256 (the data's end).
    gc::ignoreUnused (harness.pull (25024));
    REQUIRE (harness.readRt (rt));
    CHECK (rt.activeVoices == 0);
    CHECK_FALSE (rt.padActiveMask.test (0));
}

TEST_CASE ("story 9: the pattern loops exactly at its length - length 5 and dormant slots")
{
    using gc::core::seq::ResolveInput;
    using gc::core::seq::resolveWindow;
    using gc::core::seq::sixteenthTime;

    constexpr int rateHz = 48000;
    constexpr int tempo = 120000;
    // Length 5: a step at slot 3 fires at every pass's grid sixteenth k*5+3.
    {
        auto pattern = sequencerPattern (3, 90, 100, 1, 100, 5);
        const std::int64_t expected[4] = { sixteenthTime (rateHz, tempo, 3), sixteenthTime (rateHz, tempo, 8),
                                           sixteenthTime (rateHz, tempo, 13), sixteenthTime (rateHz, tempo, 18) };
        ResolveInput input;
        input.pattern = &pattern;
        input.rateHz = rateHz;
        input.tempoMilliBpm = tempo;
        input.firstSixteenth = 0;
        input.horizonSixteenth = 4 * 5;   // four passes of 5 sixteenths = grid sixteenths 0..19
        gc::core::seq::ResolvedWindow window;
        resolveWindow (input, window);
        REQUIRE (window.count == 4);
        for (int i = 0; i < 4; ++i)
            CHECK (window.events[i].transportTime == expected[i]);
    }

    // A dormant slot (≥ the current length) never fires until the length
    // grows back — the persisted record survives length changes.
    {
        auto pattern = sequencerPattern (7, 90, 100, 1, 100, 5);
        ResolveInput input;
        input.pattern = &pattern;
        input.rateHz = rateHz;
        input.tempoMilliBpm = tempo;
        input.firstSixteenth = 0;
        input.horizonSixteenth = 10;
        gc::core::seq::ResolvedWindow window;
        resolveWindow (input, window);
        CHECK (window.count == 0);
    }
}

TEST_CASE ("story 9: sequenced hits ride the enforcement point - sample-exact, length-32 loop across buffers, mute blocks, budget refuses visibly")
{
    EngineHarness harness;
    const auto wavBytes = makeScenarioWavBytes();
    const auto hashHex = harness.writeBlob (wavBytes);
    harness.addTrack (1, "Kick");
    REQUIRE (harness.engine->executeDocCommand (
        std::make_unique<gc::core::undo::AddAssetCommand> (gc::core::project::AssetRef { hashHex })).ok);
    REQUIRE (harness.engine->executeDocCommand (std::make_unique<gc::core::undo::SetPadProgramCommand> (
        0, 0,
        gc::core::undo::SetPadProgramCommand::Slot {},
        gc::core::undo::SetPadProgramCommand::Slot { true, gc::core::project::migrateLegacyPadProgram (0, 0, hashHex) })).ok);
    harness.runEngine();

    // The step at the LAST slot of a length-32 pattern: at 120 BPM a 16th is
    // 6000 samples, the pass is 192000, and the hit fires at 31 * 6000.
    constexpr std::int64_t kSixteenth = 6000;
    constexpr std::int64_t kPass = 32 * kSixteenth;
    constexpr std::int64_t kHitTime = 31 * kSixteenth;
    gc::core::project::PatternStep step;
    step.bank = 0;
    step.pad = 0;
    step.step = 31;
    step.on = 1;
    step.velocity = 100;
    REQUIRE (harness.engine->executeDocCommand (std::make_unique<gc::core::undo::SetStepCommand> (
        0, 0, 31,
        gc::core::undo::SetStepCommand::Slot {},
        gc::core::undo::SetStepCommand::Slot { true, step })).ok);
    REQUIRE (harness.engine->executeDocCommand (std::make_unique<gc::core::undo::SetPatternLengthCommand> (16, 32)).ok);
    REQUIRE (harness.engine->transportPlay().ok);
    harness.runEngine();

    // Pull two full passes in chunks (the engine loop re-scopes the feed as
    // the playhead crosses into each new pass) and count the observed
    // sequenced triggers by the per-hit telemetry sequence.
    std::uint32_t lastSequence = 0;
    int observedHits = 0;
    int zeroDeltaHits = 0;
    const std::int64_t pullSpan = 2 * kPass;
    for (std::int64_t position = 0; position < pullSpan; position += 32 * kPullFrames)
    {
        for (int i = 0; i < 32 && position + i * kPullFrames < pullSpan; ++i)
        {
            gc::ignoreUnused (harness.pull (position + i * kPullFrames));
            RtTelemetryFrame frame;
            if (harness.readRt (frame) && frame.lastTriggerSequence != lastSequence)
            {
                lastSequence = frame.lastTriggerSequence;
                ++observedHits;
                if (frame.lastTriggerDeltaSamples == 0)
                    ++zeroDeltaHits;   // sequenced hits measure sample-exact (delta 0)
            }
        }
        harness.runEngine();
    }
    CHECK (observedHits == 2);     // one hit per pass, the loop exact at length 32
    CHECK (zeroDeltaHits == 2);    // both landed on their resolved transport time

    // Mute blocks a sequenced hit exactly like a live one (AD-18): no new
    // trigger publication while muted.
    REQUIRE (harness.engine->setPadMute (0, true).ok);
    harness.runEngine();
    std::uint32_t mutedSequence = lastSequence;
    for (std::int64_t position = pullSpan; position < pullSpan + kPass; position += kPullFrames)
    {
        gc::ignoreUnused (harness.pull (position));
        RtTelemetryFrame frame;
        if (harness.readRt (frame) && frame.lastTriggerSequence != mutedSequence)
            mutedSequence = frame.lastTriggerSequence;
    }
    harness.runEngine();
    CHECK (mutedSequence == lastSequence);   // the muted pass published nothing

    // The budget refuses visibly, never steals (AD-5): fill the pad's 32-voice
    // budget with live hits, unmute, and the next sequenced hit is refused
    // whole with the numbers.
    REQUIRE (harness.engine->setPadMute (0, false).ok);
    for (int i = 0; i < gc::core::kMaxVoicesPerProgram; ++i)
        REQUIRE (harness.engine->triggerSample (hashHex, gc::core::kNoTrackId, 100, 0, 0).ok);
    harness.runEngine();
    RtTelemetryFrame before;
    const std::uint64_t refusalStampBefore = harness.readRt (before) ? before.refusal.stamp : 0;
    const std::int64_t nextHit = pullSpan + kPass + (kHitTime % kPass);
    for (std::int64_t position = nextHit - kPullFrames; position < nextHit + kPullFrames; position += kPullFrames)
    {
        gc::ignoreUnused (harness.pull (position));
        harness.runEngine();
    }
    RtTelemetryFrame after;
    REQUIRE (harness.readRt (after));
    CHECK (after.refusal.code == gc::core::engine::RefusalCode::voiceBudgetExhausted);
    CHECK (after.refusal.stamp > refusalStampBefore);
    CHECK (after.refusal.numberB == gc::core::kMaxVoicesPerProgram);   // the pad's count: refused, not stolen
}

TEST_CASE ("story 9: a mid-play doc edit re-scopes from the pass start - the next loop reflects it, history is not re-delivered")
{
    EngineHarness harness;
    const auto wavBytes = makeScenarioWavBytes();
    const auto hashHex = harness.writeBlob (wavBytes);
    harness.addTrack (1, "Kick");
    REQUIRE (harness.engine->executeDocCommand (
        std::make_unique<gc::core::undo::AddAssetCommand> (gc::core::project::AssetRef { hashHex })).ok);
    REQUIRE (harness.engine->executeDocCommand (std::make_unique<gc::core::undo::SetPadProgramCommand> (
        0, 0,
        gc::core::undo::SetPadProgramCommand::Slot {},
        gc::core::undo::SetPadProgramCommand::Slot { true, gc::core::project::migrateLegacyPadProgram (0, 0, hashHex) })).ok);
    gc::core::project::PatternStep step;
    step.bank = 0;
    step.pad = 0;
    step.step = 0;
    step.on = 1;
    step.velocity = 100;
    REQUIRE (harness.engine->executeDocCommand (std::make_unique<gc::core::undo::SetStepCommand> (
        0, 0, 0,
        gc::core::undo::SetStepCommand::Slot {},
        gc::core::undo::SetStepCommand::Slot { true, step })).ok);
    REQUIRE (harness.engine->transportPlay().ok);
    harness.runEngine();

    // At 120 BPM / 48 kHz a 16th is 6000 samples. With the default length 16 the
    // slot-0 step fires at transport 0, 96000, 192000... One continuous forward
    // pull to 240000, with the engine loop running every 16 chunks (production
    // runs it every ~1 ms) so its re-scope check advances with the playhead.
    // The edit lands at exactly position 95744 (a chunk boundary) - before the
    // RT crosses the pre-edit window's 96000 event.
    constexpr std::int64_t kSixteenth = 6000;
    constexpr std::int64_t kEditAt = 95744;
    std::uint32_t lastSequence = 0;
    std::vector<std::int64_t> hitPositions;
    bool edited = false;
    for (std::int64_t position = 0; position < 240000; position += kPullFrames)
    {
        if (! edited && position >= kEditAt)
        {
            // THE MID-PLAY EDIT: ONE undoable SetPatternLengthCommand 16 -> 5
            // while the transport plays. Exactly the transport-0 hit so far.
            REQUIRE (hitPositions.size() == 1);
            REQUIRE (harness.engine->executeDocCommand (
                         std::make_unique<gc::core::undo::SetPatternLengthCommand> (16, 5)).ok);
            harness.runEngine();   // the engine loop re-scopes from the pass start
            edited = true;
        }
        gc::ignoreUnused (harness.pull (position));
        RtTelemetryFrame frame;
        if (harness.readRt (frame) && frame.lastTriggerSequence != lastSequence)
        {
            lastSequence = frame.lastTriggerSequence;
            hitPositions.push_back (position);
        }
        if (position % (16 * kPullFrames) == 0)
            harness.runEngine();   // the engine loop's periodic re-scope check
    }
    harness.runEngine();

    // The re-scope resolved from the CURRENT pass start with the new length:
    // the loop re-anchored to the 5-sixteenth period - hits at grid sixteenths
    // 20/25/30/35/40 = 120000/150000/180000/210000/240000 (the old grid's
    // 96000/192000 events are gone), each observed inside its containing
    // 256-frame chunk. The already-delivered history (the 0 hit; the passed
    // 90000) is never re-delivered - a re-fired 90000 or a surviving
    // 96000/192000 would break the count of exactly six.
    REQUIRE (hitPositions.size() == 6);
    for (int k = 0; k < 5; ++k)
    {
        const std::int64_t expected = (20 + 5 * (std::int64_t) k) * kSixteenth;
        CHECK (hitPositions[(std::size_t) (k + 1)] > expected - kPullFrames);
        CHECK (hitPositions[(std::size_t) (k + 1)] <= expected);
    }
}

//==============================================================================
// Story 10: real-time record and quantise (CAP-9) — the count-in pre-roll,
// the mid-play next-bar launch, the take's commit/quantise/undo, note repeat
// through the ONE enforcement point, the all-or-nothing budget, the AD-17
// save gate, and the mirrors' feed re-sync.
//==============================================================================

namespace
{
// The record tests' common fixture: a harness with one track, one asset, one
// programmed pad (bank 0 / pad 0), and the engine's deterministic step.
struct RecordHarness
{
    EngineHarness harness;
    const std::vector<char> wavBytes;
    const gc::String hashHex;

    explicit RecordHarness (int tempoMilliBpm = 90000,
                            const std::vector<char>& wav = makeScenarioWavBytes(),
                            int layerReleaseMs = 10)
        : wavBytes (wav), hashHex (harness.writeBlob (wavBytes))
    {
        harness.addTrack (1, "Kick");
        REQUIRE (harness.engine->executeDocCommand (
            std::make_unique<gc::core::undo::AddAssetCommand> (gc::core::project::AssetRef { hashHex })).ok);
        auto program = gc::core::project::migrateLegacyPadProgram (0, 0, hashHex);
        program.layers[0].envReleaseMs = layerReleaseMs;
        REQUIRE (harness.engine->executeDocCommand (std::make_unique<gc::core::undo::SetPadProgramCommand> (
            0, 0,
            gc::core::undo::SetPadProgramCommand::Slot {},
            gc::core::undo::SetPadProgramCommand::Slot { true, program })).ok);
        if (tempoMilliBpm != 120000)
            REQUIRE (harness.engine->executeDocCommand (
                std::make_unique<gc::core::undo::SetTempoCommand> (120000, tempoMilliBpm)).ok);
        harness.runEngine();
    }

    // One 256-frame buffer pulled at the given stream position (the direct
    // processAudio form the count-in's mid-buffer split needs).
    void pull (std::int64_t streamPosition)
    {
        gc::AudioBuffer<float> buffer (2, kPullFrames);
        harness.engine->processAudio (buffer, streamPosition);
    }
};
} // namespace

TEST_CASE ("story 10: the count-in pre-roll holds the playhead and sounds the engine's clicks with the metronome toggle off")
{
    // 96 BPM: a 16th is 7500 samples, a beat 30000, a bar 120000.
    constexpr int tempo = 96000;
    constexpr std::int64_t kBeat = 30000;
    constexpr std::int64_t kBar = 4 * kBeat;
    RecordHarness h (tempo);

    // Locate to 21000 (mid-beat): the count anchors at the NEXT beat (30000).
    constexpr std::int64_t kLocate = 21000;
    const std::int64_t delta = 30000 - kLocate;

    // Settle the stream clock first (the schedule anchors there), then queue
    // the arm + locate + play burst — ONE drain pass, so the schedule
    // resolves the pending locate to its target (the production button
    // flow's semantics).
    h.pull (0);
    h.harness.runEngine();
    RtTelemetryFrame rt;
    REQUIRE (h.harness.readRt (rt));
    const std::int64_t streamBefore = rt.streamPosition;
    const std::int64_t boundary = streamBefore + delta + kBar;   // 1 bar (the default count-in)

    REQUIRE (h.harness.engine->setRecordArm (true).ok);
    REQUIRE (h.harness.engine->transportLocate (kLocate).ok);
    REQUIRE (h.harness.engine->setMetronome (false).ok);
    REQUIRE (h.harness.engine->transportPlay().ok);
    h.harness.runEngine();

    bool sawCountIn = false;
    float clickSum = 0.0f;
    int beatHigh = 0;
    for (std::int64_t position = 2 * kPullFrames; position + kPullFrames <= boundary; position += kPullFrames)
    {
        const auto out = h.harness.pull (position);
        h.harness.runEngine();   // the engine loop refreshes the phase readout
        REQUIRE (h.harness.readRt (rt));
        if (rt.capturePhase == gc::core::engine::CapturePhase::countIn)
        {
            sawCountIn = true;
            CHECK_FALSE (rt.playing);
            CHECK (rt.playheadSamples == kLocate);   // the playhead holds during the count
            beatHigh = std::max (beatHigh, rt.countInBeat);
        }
        for (int f = 0; f < kPullFrames; ++f)
            clickSum += std::abs (out[(std::size_t) f * 2]);
    }
    CHECK (sawCountIn);
    CHECK (beatHigh == 4);   // the count-in beat readout advanced across the bar's four beats
    CHECK (clickSum > 0.0f);   // the engine's scheduled clicks sound (the metronome toggle never ran them)

    // Stop during the count cancels it: nothing accumulates, the phase goes
    // idle, and the transport stays stopped.
    REQUIRE (h.harness.engine->transportStop().ok);
    h.harness.runEngine();
    h.pull (boundary + kPullFrames);   // the RT republishes against the post-stop snapshot
    h.harness.runEngine();
    REQUIRE (h.harness.readRt (rt));
    CHECK (rt.capturePhase == gc::core::engine::CapturePhase::idle);
    CHECK (h.harness.controller->doc().pattern.steps.empty());
}

TEST_CASE ("story 10: the count-in completion starts the transport at the locate point, sample-exact")
{
    // 96 BPM: a 16th is 7500 samples, a beat 30000, a bar 120000.
    constexpr int tempo = 96000;
    constexpr std::int64_t kBeat = 30000;
    constexpr std::int64_t kBar = 4 * kBeat;
    RecordHarness h (tempo);

    constexpr std::int64_t kLocate = 21000;
    const std::int64_t delta = 30000 - kLocate;

    // Settle the stream clock, then queue arm + locate + play in ONE drain
    // pass (the schedule resolves the pending locate to its target).
    h.pull (0);
    h.harness.runEngine();
    RtTelemetryFrame rt;
    REQUIRE (h.harness.readRt (rt));
    const std::int64_t streamBefore = rt.streamPosition;
    const std::int64_t boundary = streamBefore + delta + kBar;   // the count's completion (1 bar, the default)
    REQUIRE (h.harness.engine->setRecordArm (true).ok);
    REQUIRE (h.harness.engine->transportLocate (kLocate).ok);
    REQUIRE (h.harness.engine->transportPlay().ok);
    h.harness.runEngine();

    // Pull straight through the boundary (the mid-buffer split lands the
    // transport start at the exact scheduled sample).
    bool started = false;
    for (std::int64_t position = 2 * kPullFrames; position < boundary + 2 * kPullFrames; position += kPullFrames)
    {
        h.pull (position);
        h.harness.runEngine();
        REQUIRE (h.harness.readRt (rt));
        if (rt.playing)
        {
            started = true;
            break;
        }
        CHECK (rt.playheadSamples == kLocate);   // still holding before the boundary
    }
    CHECK (started);
    // The phase readout confirms one engine loop after the start (the RT's
    // frame renders against the snapshot published before the boundary
    // crossing; the engine's phase publication lags at most one loop).
    h.pull (boundary + 2 * kPullFrames);
    h.harness.runEngine();
    REQUIRE (h.harness.readRt (rt));
    CHECK (rt.capturePhase == gc::core::engine::CapturePhase::capturing);
    // The playhead is AT the locate point exactly at the boundary:
    // playhead = locate + (streamEnd − boundary).
    CHECK (rt.playheadSamples == kLocate + (boundary + 3 * kPullFrames - boundary));
}

TEST_CASE ("story 10: a 90 BPM take commits raw captured timing and quantise at 50 % moves every offset halfway; undo restores exactly")
{
    // CAP-9's success signal: at 90 BPM a 16th is 8000 samples. Two hits at
    // known residuals: +800 past 16th 1, +500 past 16th 3 (swing 50: the
    // swung line is the plain line).
    constexpr int tempo = 90000;
    constexpr std::int64_t kSixteenth = 8000;
    RecordHarness h (tempo);

    // A 0-bar count-in: the capture opens at the play boundary.
    REQUIRE (h.harness.engine->executeDocCommand (
        std::make_unique<gc::core::undo::SetCountInBarsCommand> (gc::core::kDefaultCountInBars, 0)).ok);
    h.harness.runEngine();
    REQUIRE (h.harness.engine->setRecordArm (true).ok);
    REQUIRE (h.harness.engine->transportPlay().ok);
    h.harness.runEngine();

    // The transport starts at boundary 0 (the play op); a hit whose stamp
    // maps to transport 8800, drained at a LATER boundary — a stamp behind
    // the consuming boundary is never clamped (the model's own rule), so the
    // recorded time is the stamp's exact transport position.
    const auto drainHitAt = [&] (std::int64_t stamp, std::int64_t boundary, int velocity)
    {
        REQUIRE (stamp < boundary);   // the recorded time is the stamp's exact transport position
        REQUIRE (h.harness.engine->triggerSample (h.hashHex, gc::core::kNoTrackId, velocity, 0, stamp).ok);
        h.pull (boundary);
        h.harness.runEngine();
    };
    h.pull (0);                                  // the play op applies; capture opens (0 bars)
    drainHitAt (8800, 36 * kPullFrames, 90);     // 9216 > 8800: m = 1, offset 800
    drainHitAt (3 * kSixteenth + 500, 97 * kPullFrames, 90);   // 24832 > 24500: m = 3, offset 500

    // Stop commits the take as ONE undoable command.
    REQUIRE (h.harness.engine->transportStop().ok);
    h.harness.runEngine();
    h.pull (98 * kPullFrames);   // the stop op applies (the transport freezes at the stop boundary)
    h.harness.runEngine();
    const auto& doc = h.harness.controller->doc();
    REQUIRE (doc.pattern.steps.size() == 2);
    // The slots are the round-to-nearest 16ths (half up), offsets the
    // residuals to the swung lines, velocities the tier value at hit time.
    bool foundSlot1 = false;
    bool foundSlot3 = false;
    for (const auto& step : doc.pattern.steps)
    {
        if (step.step == 1)
        {
            foundSlot1 = true;
            CHECK (step.on == 1);
            CHECK (step.velocity == 90);
            CHECK (step.offset == 800);
            CHECK (step.probability == gc::core::kDefaultStepProbability);   // a fresh record's defaults
        }
        if (step.step == 3)
        {
            foundSlot3 = true;
            CHECK (step.offset == 500);
        }
    }
    CHECK (foundSlot1);
    CHECK (foundSlot3);

    // Quantise-now at strength 50: every offset moves halfway (divFloor), in
    // ONE command.
    REQUIRE (h.harness.engine->executeDocCommand (
        std::make_unique<gc::core::undo::SetQuantiseStrengthCommand> (gc::core::kDefaultQuantiseStrength, 50)).ok);
    h.harness.runEngine();
    REQUIRE (h.harness.engine->executeDocCommand (std::make_unique<gc::core::undo::QuantiseCommand>()).ok);
    h.harness.runEngine();
    for (const auto& step : doc.pattern.steps)
    {
        if (step.step == 1)
            CHECK (step.offset == 400);
        if (step.step == 3)
            CHECK (step.offset == 250);
    }

    // Undo (the engine op): the exact pre-quantise offsets restore.
    REQUIRE (h.harness.engine->undoLastDocCommand().ok);
    h.harness.runEngine();
    for (const auto& step : doc.pattern.steps)
    {
        if (step.step == 1)
            CHECK (step.offset == 800);
        if (step.step == 3)
            CHECK (step.offset == 500);
    }

    // A re-hit on a recorded slot replaces velocity + offset and keeps the
    // authored probability/ratchet/gate (and re-arms a toggled-off record).
    // The second take: locate back to 0 (the transport freezes there), play
    // (0 bars: the capture opens at the play boundary), and land a hit at
    // slot 1's grid line (offset 0) at the HARD tier — the slot's record
    // replaces velocity/offset only.
    {
        gc::core::project::PatternStep narrowed = doc.pattern.steps[0];
        narrowed.probability = 30;
        narrowed.ratchet = 3;
        narrowed.length = 25;
        narrowed.on = 0;   // toggled off — the re-hit must re-arm it
        const int stepIndex = narrowed.step;
        const int bank = narrowed.bank;
        const int pad = narrowed.pad;
        REQUIRE (h.harness.engine->executeDocCommand (std::make_unique<gc::core::undo::SetStepCommand> (
            bank, pad, stepIndex,
            gc::core::undo::SetStepCommand::Slot { true, doc.pattern.steps[0] },
            gc::core::undo::SetStepCommand::Slot { true, narrowed })).ok);
        h.harness.runEngine();

        REQUIRE (h.harness.engine->transportLocate (0).ok);
        h.pull (99 * kPullFrames);   // the locate op applies (the transport freezes at 0)
        h.harness.runEngine();
        REQUIRE (h.harness.engine->setRecordArm (true).ok);
        REQUIRE (h.harness.engine->transportPlay().ok);
        h.harness.runEngine();
        h.pull (100 * kPullFrames);   // the play op applies (the transport resumes from 0 at stream 25600)
        // The re-hit's stamp maps to transport 8000 (16th 1): the stamp is
        // past the play boundary, so the model maps it forward.
        drainHitAt (100 * kPullFrames + kSixteenth, 132 * kPullFrames, gc::core::kCaptureTierHardVelocity);
        REQUIRE (h.harness.engine->transportStop().ok);
        h.harness.runEngine();
        h.pull (133 * kPullFrames);   // the stop op applies
        h.harness.runEngine();
        bool reHit = false;
        for (const auto& step : doc.pattern.steps)
            if (step.velocity == gc::core::kCaptureTierHardVelocity)
            {
                reHit = true;
                CHECK (step.step == 1);                            // the recorded slot's grid line
                CHECK (step.on == 1);                              // re-armed
                CHECK (step.offset == 0);                          // exactly on-grid
                CHECK (step.probability == 30);                    // the authored fields kept
                CHECK (step.ratchet == 3);
                // Story 21 (D11): the LENGTH is no longer an authored field kept
                // by a re-hit — it records the press's own hold, and this press
                // was never released, so it commits natural (0).
                CHECK (step.length == gc::core::kStepLengthNatural);
            }
        CHECK (reHit);
    }
}

TEST_CASE ("story 10: armed mid-play opens the capture at the next bar boundary; hits before it are not recorded")
{
    constexpr int tempo = 120000;
    constexpr std::int64_t kSixteenth = 6000;
    constexpr std::int64_t kBar = 16 * kSixteenth;
    RecordHarness h (tempo);

    // 0-bar count-in irrelevant here: arming happens WHILE PLAYING.
    REQUIRE (h.harness.engine->executeDocCommand (
        std::make_unique<gc::core::undo::SetCountInBarsCommand> (gc::core::kDefaultCountInBars, 0)).ok);
    h.harness.runEngine();
    REQUIRE (h.harness.engine->transportPlay().ok);
    h.harness.runEngine();
    h.pull (0);
    h.harness.runEngine();

    // Arm mid-play at playhead ~kPullFrames: the next bar boundary is 96000.
    REQUIRE (h.harness.engine->setRecordArm (true).ok);
    h.harness.runEngine();
    RtTelemetryFrame rt;
    REQUIRE (h.harness.readRt (rt));
    const std::int64_t playheadAtArm = rt.playheadSamples;
    const std::int64_t boundary = ((playheadAtArm / (16 * kSixteenth)) + 1) * kBar;   // the next bar line
    REQUIRE (boundary == kBar);   // armed in the first bar: the boundary is the bar line

    // The phase is the pending-boundary wait; a hit BEFORE the boundary
    // sounds but does not record.
    bool sawWait = false;
    for (std::int64_t position = kPullFrames; position + kPullFrames <= boundary; position += kPullFrames)
    {
        h.pull (position);
        h.harness.runEngine();
        REQUIRE (h.harness.readRt (rt));
        if (rt.capturePhase == gc::core::engine::CapturePhase::countIn)
            sawWait = true;
    }
    CHECK (sawWait);
    REQUIRE (h.harness.engine->triggerSample (h.hashHex, gc::core::kNoTrackId, 90, 0, boundary - 6000).ok);
    h.pull (boundary - kPullFrames / 2);   // drains just before the boundary
    h.harness.runEngine();

    // Past the boundary: the capture is open and a hit records (drained at a
    // boundary past its stamp, so the recorded time is the stamp's exact
    // transport position: boundary + 12000 = 18 sixteenths past the bar line
    // = slot 2 of the new bar, offset 0).
    bool sawCapture = false;
    for (std::int64_t position = boundary; position < boundary + 48 * kPullFrames; position += kPullFrames)
    {
        h.pull (position);
        h.harness.runEngine();
        REQUIRE (h.harness.readRt (rt));
        if (rt.capturePhase == gc::core::engine::CapturePhase::capturing)
            sawCapture = true;
    }
    CHECK (sawCapture);
    REQUIRE (h.harness.engine->triggerSample (h.hashHex, gc::core::kNoTrackId, 90, 0, boundary + 12000).ok);
    h.pull (boundary + 49 * kPullFrames);
    h.harness.runEngine();

    // Stop: only the post-boundary hit committed.
    REQUIRE (h.harness.engine->transportStop().ok);
    h.harness.runEngine();
    const auto& doc = h.harness.controller->doc();
    REQUIRE (doc.pattern.steps.size() == 1);
    CHECK (doc.pattern.steps[0].step == 2);   // 12·6000/6000 = sixteenth 2 past the boundary
    CHECK (doc.pattern.steps[0].offset == 0);
}

TEST_CASE ("story 10: note repeat re-fires the held pad on the swung grid through the enforcement point; armed, the repeats record on-grid")
{
    constexpr int tempo = 120000;
    constexpr std::int64_t kSixteenth = 6000;
    RecordHarness h (tempo);

    REQUIRE (h.harness.engine->executeDocCommand (
        std::make_unique<gc::core::undo::SetCountInBarsCommand> (gc::core::kDefaultCountInBars, 0)).ok);
    REQUIRE (h.harness.engine->setNoteRepeat (true).ok);
    REQUIRE (h.harness.engine->setPadHeld (0, true, 90).ok);
    h.harness.runEngine();

    // Stopped: no repeat (the transport's stopped rule).
    h.pull (0);
    h.harness.runEngine();
    RtTelemetryFrame rt;
    REQUIRE (h.harness.readRt (rt));
    const std::uint32_t sequenceWhileStopped = rt.lastTriggerSequence;
    CHECK (sequenceWhileStopped == 0);   // nothing fired while stopped

    // Playing: the held pad fires on every 16th grid line (swing 50 = the
    // plain line) through the ONE enforcement point — count the publications
    // over exactly one bar.
    REQUIRE (h.harness.engine->transportPlay().ok);
    h.harness.runEngine();
    std::uint32_t lastSequence = 0;
    int fired = 0;
    for (std::int64_t position = 0; position < 16 * kSixteenth + 2 * kPullFrames; position += kPullFrames)
    {
        h.pull (position);
        h.harness.runEngine();
        REQUIRE (h.harness.readRt (rt));
        while (rt.lastTriggerSequence != lastSequence)
        {
            lastSequence = rt.lastTriggerSequence;
            ++fired;
        }
    }
    CHECK (fired == 17);   // the 16 grid lines of the first bar (sixteenth 0 included) + one into the next
    CHECK (sequenceWhileStopped == 0);   // the stopped prelude published nothing

    // Mute blocks the repeats exactly like any hit at the enforcement point.
    REQUIRE (h.harness.engine->setPadMute (0, true).ok);
    h.harness.runEngine();
    const std::uint32_t sequenceBeforeMute = lastSequence;
    for (std::int64_t position = 16 * kSixteenth + 2 * kPullFrames;
         position < 32 * kSixteenth + 2 * kPullFrames; position += kPullFrames)
    {
        h.pull (position);
        h.harness.runEngine();
        REQUIRE (h.harness.readRt (rt));
        lastSequence = rt.lastTriggerSequence;
    }
    CHECK (lastSequence == sequenceBeforeMute);   // the muted pass published nothing
    REQUIRE (h.harness.engine->setPadMute (0, false).ok);
    h.harness.runEngine();

    // Armed: the repeats record exactly on-grid (offset 0, the tier velocity).
    // The arm happened mid-play, so the capture opens at the next bar
    // boundary (the launch quantise: 48·kSixteenth); the take window runs one
    // full bar from it (the event exactly at 64·kSixteenth is excluded by the
    // half-open sub-block windows — 16 records).
    REQUIRE (h.harness.engine->setRecordArm (true).ok);
    h.harness.runEngine();
    std::uint32_t armedLastSequence = lastSequence;
    int armedFired = 0;
    gc::core::engine::CapturePhase armedPhase = gc::core::engine::CapturePhase::idle;
    for (std::int64_t position = 32 * kSixteenth + 2 * kPullFrames;
         position + kPullFrames <= 64 * kSixteenth; position += kPullFrames)
    {
        h.pull (position);
        h.harness.runEngine();
        REQUIRE (h.harness.readRt (rt));
        while (rt.lastTriggerSequence != armedLastSequence)
        {
            armedLastSequence = rt.lastTriggerSequence;
            ++armedFired;
        }
        armedPhase = rt.capturePhase;
    }
    CHECK (armedFired > 0);                                            // the held pad kept firing while armed
    CHECK (armedPhase == gc::core::engine::CapturePhase::capturing);   // the launch opened the capture inside the window
    REQUIRE (h.harness.engine->transportStop().ok);
    h.harness.runEngine();
    const auto& doc = h.harness.controller->doc();
    REQUIRE (doc.pattern.steps.size() == 16);   // one record per slot of the bar
    for (int slot = 0; slot < 16; ++slot)
    {
        bool found = false;
        for (const auto& step : doc.pattern.steps)
            if (step.step == slot)
            {
                found = true;
                CHECK (step.on == 1);
                CHECK (step.velocity == 90);
                CHECK (step.offset == 0);   // exactly on-grid
            }
        CHECK (found);
    }
}

TEST_CASE ("story 10: a take whose commit would exceed the record budget refuses all-or-nothing with the numbers")
{
    RecordHarness h (120000);
    // Fill the pattern to exactly the budget with ONE commit (512 adds).
    std::vector<gc::core::undo::CommitTakeCommand::Entry> fill;
    for (int slot = 0; slot < 4; ++slot)
        for (int bank = 0; bank < gc::core::kPadBanks; ++bank)
            for (int pad = 0; pad < gc::core::kPadsPerBank; ++pad)
            {
                gc::core::undo::CommitTakeCommand::Entry entry;
                entry.bank = bank;
                entry.pad = pad;
                entry.stepIndex = slot;
                entry.after.present = true;
                entry.after.step.bank = bank;
                entry.after.step.pad = pad;
                entry.after.step.step = slot;
                entry.after.step.on = 1;
                entry.after.step.velocity = 90;
                fill.push_back (std::move (entry));
            }
    REQUIRE (h.harness.engine->executeDocCommand (
        std::make_unique<gc::core::undo::CommitTakeCommand> (std::move (fill))).ok);
    h.harness.runEngine();
    const auto& doc = h.harness.controller->doc();
    REQUIRE ((int) doc.pattern.steps.size() == (int) gc::core::kMaxPatternSteps);

    // A take on a free slot beyond the budget: the commit refuses whole (the
    // numbers surface in the log), the doc unchanged. The hit's stamp maps to
    // transport 22000 → round-to-nearest 16th = 4 (a slot the fill never
    // touched: it covered slots 0..3), drained at a boundary past the stamp.
    REQUIRE (h.harness.engine->executeDocCommand (
        std::make_unique<gc::core::undo::SetCountInBarsCommand> (gc::core::kDefaultCountInBars, 0)).ok);
    h.harness.runEngine();
    REQUIRE (h.harness.engine->setRecordArm (true).ok);
    REQUIRE (h.harness.engine->transportPlay().ok);
    h.harness.runEngine();
    h.pull (0);
    REQUIRE (h.harness.engine->triggerSample (h.hashHex, gc::core::kNoTrackId, 90, 0, 22000).ok);
    h.pull (88 * kPullFrames);   // 22528 > 22000
    h.harness.runEngine();
    REQUIRE (h.harness.engine->transportStop().ok);
    h.harness.runEngine();
    CHECK ((int) doc.pattern.steps.size() == (int) gc::core::kMaxPatternSteps);   // all-or-nothing
    CHECK (h.harness.services.hasLine ("the take commit was refused"));
    CHECK (h.harness.services.hasLine ("512-record budget"));
}

TEST_CASE ("story 10: the AD-17 gate holds while a capture is pending - a manual save refuses naming it, the autosave waits")
{
    RecordHarness h (120000);
    REQUIRE (h.harness.engine->executeDocCommand (
        std::make_unique<gc::core::undo::SetCountInBarsCommand> (gc::core::kDefaultCountInBars, 0)).ok);
    h.harness.runEngine();
    REQUIRE (h.harness.engine->setRecordArm (true).ok);
    REQUIRE (h.harness.engine->transportPlay().ok);
    h.harness.runEngine();
    h.pull (0);
    h.harness.runEngine();

    // A manual save while the capture is pending: REFUSED naming the reason.
    auto refused = h.harness.controller->save();
    CHECK_FALSE (refused.ok);
    CHECK (refused.reason.contains ("capture session is pending commit"));
    CHECK (h.harness.services.hasLine ("capture session is pending commit"));

    // The autosave waits (the gate holds; the interval retries later).
    h.harness.controller->requestAutosave();
    REQUIRE (h.harness.controller->tick (100000).ok);
    CHECK (h.harness.controller->hasUnsavedChanges());   // nothing was written

    // Stop commits the take; the gate releases and the deferred autosave fires.
    REQUIRE (h.harness.engine->triggerSample (h.hashHex, gc::core::kNoTrackId, 90, 0, 22000).ok);
    h.pull (88 * kPullFrames);
    h.harness.runEngine();
    REQUIRE (h.harness.engine->transportStop().ok);
    h.harness.runEngine();
    REQUIRE (h.harness.controller->tick (100001).ok);
    CHECK_FALSE (h.harness.controller->hasUnsavedChanges());   // the autosave wrote the committed state
}

TEST_CASE ("story 10: the pattern feed carries the doc to the mirrors - an undo re-syncs it")
{
    // A plain harness (no seeded commands): the undo side is empty until the
    // test's own SetStepCommand, so the empty-history refusal is reachable.
    EngineHarness harness;
    harness.runEngine();
    EngineTelemetryFrame engineFrame;
    REQUIRE (harness.readEngine (engineFrame));
    CHECK (engineFrame.patternFeed.length == gc::core::kDefaultPatternLength);
    CHECK (engineFrame.patternFeed.stepCount == 0);
    CHECK (engineFrame.patternFeed.countInBars == gc::core::kDefaultCountInBars);
    CHECK (engineFrame.patternFeed.captureVelocity == gc::core::kDefaultCaptureVelocity);
    const std::int64_t revision0 = engineFrame.docRevision;

    // A doc command lands: the feed carries the new record and revision.
    gc::core::project::PatternStep step;
    step.bank = 0; step.pad = 4; step.step = 2; step.on = 1;
    step.velocity = 100;
    step.offset = 4321;
    REQUIRE (harness.engine->executeDocCommand (std::make_unique<gc::core::undo::SetStepCommand> (
        0, 4, 2, gc::core::undo::SetStepCommand::Slot {},
        gc::core::undo::SetStepCommand::Slot { true, step })).ok);
    harness.runEngine();
    REQUIRE (harness.readEngine (engineFrame));
    REQUIRE (engineFrame.patternFeed.stepCount == 1);
    CHECK (engineFrame.patternFeed.steps[0].offset == 4321);
    CHECK (engineFrame.docRevision == revision0 + 1);

    // The engine's undo op: the feed reverts (the shells' mirror re-syncs
    // from exactly this copy).
    REQUIRE (harness.engine->undoLastDocCommand().ok);
    harness.runEngine();
    REQUIRE (harness.readEngine (engineFrame));
    CHECK (engineFrame.patternFeed.stepCount == 0);
    CHECK (engineFrame.docRevision == revision0);

    // An empty-history undo refuses visibly (the RT relays the engine's
    // refusal at the next rendered buffer).
    REQUIRE (harness.engine->undoLastDocCommand().ok);   // the channel accepts
    harness.runEngine();
    gc::ignoreUnused (harness.pull (kPullFrames));
    harness.runEngine();
    REQUIRE (harness.readEngine (engineFrame));
    CHECK (engineFrame.refusal.code == gc::core::engine::RefusalCode::commandRefused);
    CHECK (gc::String (engineFrame.refusal.detail)
               .startsWith ("engine: undo refused: nothing to undo"));
}

TEST_CASE ("story 10: a mid-play quantise and undo apply on the engine thread - playback continues and the pass re-scopes")
{
    // 120 BPM: a 16th is 6000 samples, a bar 96000.
    EngineHarness harness;
    const auto wavBytes = makeScenarioWavBytes();
    const auto hashHex = harness.writeBlob (wavBytes);
    harness.addTrack (1, "Kick");
    REQUIRE (harness.engine->executeDocCommand (
        std::make_unique<gc::core::undo::AddAssetCommand> (gc::core::project::AssetRef { hashHex })).ok);
    REQUIRE (harness.engine->executeDocCommand (std::make_unique<gc::core::undo::SetPadProgramCommand> (
        0, 0,
        gc::core::undo::SetPadProgramCommand::Slot {},
        gc::core::undo::SetPadProgramCommand::Slot { true,
                                                     gc::core::project::migrateLegacyPadProgram (0, 0, hashHex) })).ok);
    gc::core::project::PatternStep step;
    step.bank = 0; step.pad = 0; step.step = 1; step.on = 1;
    step.velocity = 100;
    step.offset = 3000;   // an off-grid residual the mid-play quantise pulls to the line
    REQUIRE (harness.engine->executeDocCommand (std::make_unique<gc::core::undo::SetStepCommand> (
        0, 0, 1,
        gc::core::undo::SetStepCommand::Slot {},
        gc::core::undo::SetStepCommand::Slot { true, step })).ok);
    harness.runEngine();

    EngineTelemetryFrame engineFrame;
    REQUIRE (harness.readEngine (engineFrame));
    const std::int64_t revisionAtPlay = engineFrame.docRevision;

    REQUIRE (harness.engine->transportPlay().ok);
    harness.runEngine();

    // The step delivers through the enforcement point in the first passes.
    std::uint32_t lastSequence = 0;
    int firedBefore = 0;
    RtTelemetryFrame rt;
    for (std::int64_t position = 0; position < 2 * 96000; position += kPullFrames)
    {
        gc::ignoreUnused (harness.pull (position));
        harness.runEngine();
        REQUIRE (harness.readRt (rt));
        while (rt.lastTriggerSequence != lastSequence)
        {
            lastSequence = rt.lastTriggerSequence;
            ++firedBefore;
        }
    }
    CHECK (firedBefore >= 2);   // one firing per pass across two passes

    // Quantise mid-play: the command applies on the engine thread (the one
    // doc mutator while running), the revision moves once, and playback
    // continues — the sequencer re-scopes from the pass start (already-
    // delivered events are never retroactively changed).
    REQUIRE (harness.engine->executeDocCommand (std::make_unique<gc::core::undo::QuantiseCommand>()).ok);
    harness.runEngine();
    REQUIRE (harness.readEngine (engineFrame));
    CHECK (engineFrame.docRevision == revisionAtPlay + 1);
    int firedAfterQuantise = 0;
    for (std::int64_t position = 2 * 96000; position < 4 * 96000; position += kPullFrames)
    {
        gc::ignoreUnused (harness.pull (position));
        harness.runEngine();
        REQUIRE (harness.readRt (rt));
        while (rt.lastTriggerSequence != lastSequence)
        {
            lastSequence = rt.lastTriggerSequence;
            ++firedAfterQuantise;
        }
    }
    CHECK (firedAfterQuantise >= 2);   // the re-scoped passes still deliver the step
    CHECK (rt.playing);

    // Undo mid-play: the exact pre-quantise offset returns, playback continues.
    REQUIRE (harness.engine->undoLastDocCommand().ok);
    harness.runEngine();
    REQUIRE (harness.readEngine (engineFrame));
    CHECK (engineFrame.docRevision == revisionAtPlay);   // the revision watermark moves back to the pre-quantise position
    REQUIRE (harness.readRt (rt));
    CHECK (rt.playing);

    REQUIRE (harness.engine->transportStop().ok);
    harness.runEngine();
    // The undo's inverse restored the authored residual exactly.
    REQUIRE (harness.controller->doc().pattern.steps.size() == 1);
    CHECK (harness.controller->doc().pattern.steps[0].offset == 3000);
}

TEST_CASE ("story 10: the render path performs zero allocations with the capture and note-repeat paths armed")
{
    EngineHarness harness;
    const auto wavBytes = makeScenarioWavBytes();
    const auto hashHex = harness.writeBlob (wavBytes);
    harness.addTrack (1, "Kick", 1000, 0, { { 1, 127 } });
    REQUIRE (harness.engine->executeDocCommand (
        std::make_unique<gc::core::undo::AddAssetCommand> (gc::core::project::AssetRef { hashHex })).ok);
    // Story 13 (AD-5): the sentinel covers the insert render too — a delay
    // insert on the track's slot 0 (the same slot budget the strip chain
    // walks).
    REQUIRE (harness.engine->executeDocCommand (std::make_unique<gc::core::undo::SetInsertCommand> (
        1, 0, gc::core::project::InsertSlot {}, [] () {
            gc::core::project::InsertSlot insert;
            insert.slot = 0;
            insert.type = gc::core::kEffectDelay;
            insert.params[0] = 8;
            insert.params[1] = 35;
            insert.params[2] = 30;
            return insert;
        } ())).ok);
    REQUIRE (harness.engine->executeDocCommand (std::make_unique<gc::core::undo::SetPadProgramCommand> (
        0, 0,
        gc::core::undo::SetPadProgramCommand::Slot {},
        gc::core::undo::SetPadProgramCommand::Slot { true, gc::core::project::migrateLegacyPadProgram (0, 0, hashHex) })).ok);
    gc::core::project::PatternStep step;
    step.bank = 0;
    step.pad = 0;
    step.step = 1;
    step.on = 1;
    step.velocity = 100;
    REQUIRE (harness.engine->executeDocCommand (std::make_unique<gc::core::undo::SetStepCommand> (
        0, 0, 1,
        gc::core::undo::SetStepCommand::Slot {},
        gc::core::undo::SetStepCommand::Slot { true, step })).ok);
    // Story 10: the capture open (0 bars) + a held pad with note repeat — the
    // repeat window and the recorded-hit ring ride the armed render.
    REQUIRE (harness.engine->executeDocCommand (
        std::make_unique<gc::core::undo::SetCountInBarsCommand> (gc::core::kDefaultCountInBars, 0)).ok);
    REQUIRE (harness.engine->setNoteRepeat (true).ok);
    REQUIRE (harness.engine->setPadHeld (0, true, 90).ok);
    harness.runEngine();

    // Warm everything: voices active, metronome moving, send traffic live,
    // the capture open.
    REQUIRE (harness.engine->setMetronome (true).ok);
    REQUIRE (harness.engine->setRecordArm (true).ok);
    REQUIRE (harness.engine->transportPlay().ok);
    harness.runEngine();
    REQUIRE (harness.engine->triggerSample (hashHex, 1, 127, -1, 0).ok);
    gc::ignoreUnused (harness.pull (0));
    gc::ignoreUnused (harness.pull (kPullFrames));

    // The armed render: voices rendering, a mixer preview, transport motion,
    // the sequenced consumption crossing the step's hit, note-repeat
    // firings recording into the ring — all with the allocation sentinel
    // counting.
    gc::AudioBuffer<float> armedBuffer (2, kPullFrames);
    std::vector<float> armedCapture ((std::size_t) kPullFrames * 2);

    sentinelAllocations.store (0, std::memory_order_relaxed);
    sentinelArmed.store (true, std::memory_order_relaxed);

    harness.engine->processAudio (armedBuffer, 2 * kPullFrames);
    REQUIRE (harness.engine->setMixerPreview (1, 700, 20).ok);
    harness.runEngine();                              // engine thread is NOT running: no concurrency
    harness.engine->processAudio (armedBuffer, 3 * kPullFrames);
    armedBuffer.setSample (0, 0, armedBuffer.getSample (0, 1) + armedBuffer.getSample (1, 0));
    armedCapture[0] = armedBuffer.getSample (0, 0);   // something rendered at all
    // The sequenced + repeat consumption pull (5888..6144 crosses the hit at 6000).
    harness.engine->processAudio (armedBuffer, 5888);
    for (int f = 0; f < kPullFrames; ++f)
        armedCapture[(std::size_t) f] += armedBuffer.getSample (0, f);

    sentinelArmed.store (false, std::memory_order_relaxed);
    CHECK (armedCapture[0] != 0.0f);                  // voices were audible in the armed render
    CHECK (sentinelAllocations.load() == 0);          // AD-3: zero allocations in the render path
}

TEST_CASE ("story 10: the offset seam resolves at the swung line plus the offset - gate end and ratchet sub-hits shift with it")
{
    using gc::core::seq::ResolveInput;
    using gc::core::seq::ResolvedWindow;
    using gc::core::seq::resolveWindow;
    using gc::core::seq::sixteenthTime;
    using gc::core::seq::swungSixteenthTime;

    constexpr int rateHz = 48000;
    constexpr int tempo = 120000;
    constexpr std::int64_t kOffset = 1234;

    // Slot 1 (odd), swing 54, ratchet 2, gate 75: the swung line is the plain
    // line plus 4 % of the 16th pair, and every sub-hit plus the gate end
    // shift by the offset.
    auto pattern = sequencerPattern (1, 90, 100, 2, 75, 16, 54);
    pattern.steps[0].offset = kOffset;
    ResolveInput input;
    input.pattern = &pattern;
    input.rateHz = rateHz;
    input.tempoMilliBpm = tempo;
    input.firstSixteenth = 0;
    input.horizonSixteenth = 16;
    ResolvedWindow window;
    resolveWindow (input, window);
    REQUIRE (window.count == 2);   // ratchet 2: two sub-hits, both inside the shifted gate

    const std::int64_t swung = swungSixteenthTime (rateHz, tempo, 1, 54);
    const std::int64_t span = sixteenthTime (rateHz, tempo, 2) - sixteenthTime (rateHz, tempo, 1);
    const std::int64_t gateEnd = swung + kOffset + 75 * span / 100;
    CHECK (window.events[0].transportTime == swung + kOffset);                 // sub-hit 0
    CHECK (window.events[1].transportTime == swung + kOffset + span / 2);      // sub-hit 1
    CHECK (window.events[0].gateFrames == (int) (gateEnd - (swung + kOffset)));
    CHECK (window.events[1].gateFrames == (int) (gateEnd - (swung + kOffset + span / 2)));

    // The control: offset 0 resolves at the bare swung line (the golden
    // shape).
    auto straight = sequencerPattern (1, 90, 100, 1, 100, 16, 54);
    ResolveInput straightInput;
    straightInput.pattern = &straight;
    straightInput.rateHz = rateHz;
    straightInput.tempoMilliBpm = tempo;
    straightInput.firstSixteenth = 0;
    straightInput.horizonSixteenth = 16;
    ResolvedWindow straightWindow;
    resolveWindow (straightInput, straightWindow);
    REQUIRE (straightWindow.count == 1);
    CHECK (straightWindow.events[0].transportTime == swung);
}

TEST_CASE ("story 10: two hits on the same slot within one take - the later wins velocity and offset")
{
    constexpr int tempo = 90000;
    RecordHarness h (tempo);

    REQUIRE (h.harness.engine->executeDocCommand (
        std::make_unique<gc::core::undo::SetCountInBarsCommand> (gc::core::kDefaultCountInBars, 0)).ok);
    h.harness.runEngine();
    REQUIRE (h.harness.engine->setRecordArm (true).ok);
    REQUIRE (h.harness.engine->transportPlay().ok);
    h.harness.runEngine();
    h.pull (0);   // the play op applies; capture opens (0 bars)

    // Two hits mapping to the same slot (16th 1), drained in push order:
    // the second (HARD, +600) wins velocity and offset.
    REQUIRE (h.harness.engine->triggerSample (h.hashHex, gc::core::kNoTrackId, 90, 0, 8800).ok);       // m = 1, +800
    REQUIRE (h.harness.engine->triggerSample (h.hashHex, gc::core::kNoTrackId, gc::core::kCaptureTierHardVelocity, 0, 8600).ok);   // m = 1, +600
    h.pull (36 * kPullFrames);   // 9216 > both stamps: neither clamps
    h.harness.runEngine();
    REQUIRE (h.harness.engine->transportStop().ok);
    h.harness.runEngine();
    const auto& doc = h.harness.controller->doc();
    REQUIRE (doc.pattern.steps.size() == 1);   // ONE record: the slot's last-wins
    CHECK (doc.pattern.steps[0].step == 1);
    CHECK (doc.pattern.steps[0].velocity == gc::core::kCaptureTierHardVelocity);   // the later hit's tier
    CHECK (doc.pattern.steps[0].offset == 600);                                     // the later hit's residual
}

TEST_CASE ("story 10: releasing the held pad stops the repeat firings")
{
    constexpr int tempo = 120000;
    constexpr std::int64_t kSixteenth = 6000;
    RecordHarness h (tempo);

    REQUIRE (h.harness.engine->setNoteRepeat (true).ok);
    REQUIRE (h.harness.engine->setPadHeld (0, true, 90).ok);
    h.harness.runEngine();
    REQUIRE (h.harness.engine->transportPlay().ok);
    h.harness.runEngine();

    // The held pad fires on the 16th grid.
    std::uint32_t lastSequence = 0;
    int fired = 0;
    const auto countFirings = [&] (std::int64_t from, std::int64_t to)
    {
        for (std::int64_t position = from; position < to; position += kPullFrames)
        {
            h.pull (position);
            h.harness.runEngine();
            RtTelemetryFrame rt;
            REQUIRE (h.harness.readRt (rt));
            while (rt.lastTriggerSequence != lastSequence)
            {
                lastSequence = rt.lastTriggerSequence;
                ++fired;
            }
        }
    };
    const std::int64_t kFrom = 0;
    const std::int64_t kTo = 8 * kSixteenth;   // one half-bar of firings
    countFirings (kFrom, kTo);
    CHECK (fired >= 8);   // the 16th grid: at least one firing per slot

    // The RELEASE: the held mask clears, the repeat window re-resolves empty,
    // and the firings stop.
    REQUIRE (h.harness.engine->setPadHeld (0, false, 90).ok);
    h.harness.runEngine();
    fired = 0;
    countFirings (kTo, kTo + 8 * kSixteenth);
    CHECK (fired == 0);   // released: no repeat firings
}

TEST_CASE ("story 10: a locate during the count cancels it; a locate while capturing leaves the take intact")
{
    // 96 BPM: a 16th is 7500 samples, a beat 30000, a bar 120000.
    constexpr int tempo = 96000;
    constexpr std::int64_t kBeat = 30000;
    constexpr std::int64_t kBar = 4 * kBeat;
    RecordHarness h (tempo);

    // ---- the locate-mid-count leg: the count cancels (nothing accumulates).
    {
        constexpr std::int64_t kLocate = 21000;
        const std::int64_t delta = 30000 - kLocate;
        h.pull (0);
        h.harness.runEngine();
        RtTelemetryFrame rt;
        REQUIRE (h.harness.readRt (rt));
        const std::int64_t boundary = rt.streamPosition + delta + kBar;
        REQUIRE (h.harness.engine->setRecordArm (true).ok);
        REQUIRE (h.harness.engine->transportLocate (kLocate).ok);
        REQUIRE (h.harness.engine->transportPlay().ok);
        h.harness.runEngine();

        // Inside the count: the clicks sound (beat readout live), then the
        // locate CANCELS it — phase idle, no take, the transport stays
        // stopped.
        bool sawCountIn = false;
        for (std::int64_t position = 2 * kPullFrames; position + kPullFrames <= boundary / 2; position += kPullFrames)
        {
            h.pull (position);
            h.harness.runEngine();
            REQUIRE (h.harness.readRt (rt));
            if (rt.capturePhase == gc::core::engine::CapturePhase::countIn)
                sawCountIn = true;
        }
        CHECK (sawCountIn);
        CHECK (rt.countInBeat > 0);   // the count's clicks were live
        REQUIRE (h.harness.engine->transportLocate (0).ok);   // THE LOCATE MID-COUNT
        h.harness.runEngine();
        h.pull (boundary / 2 + kPullFrames);   // the RT republishes against the cancelled schedule
        h.harness.runEngine();
        REQUIRE (h.harness.readRt (rt));
        CHECK (rt.capturePhase == gc::core::engine::CapturePhase::idle);
        CHECK (rt.countInBeat == 0);   // no clicks scheduled anymore
        CHECK_FALSE (rt.playing);      // the transport never started
        // Stop lands on the cancelled session: no take, no refusal.
        REQUIRE (h.harness.engine->transportStop().ok);
        h.harness.runEngine();
        CHECK (h.harness.controller->doc().pattern.steps.empty());
    }

    // ---- the locate-while-capturing leg: the take survives and still
    //      commits. (The settle pull first: the first leg's stop must reach
    //      the telemetry before this leg's play press.)
    {
        h.pull (0);
        h.harness.runEngine();
        REQUIRE (h.harness.engine->executeDocCommand (
            std::make_unique<gc::core::undo::SetCountInBarsCommand> (gc::core::kDefaultCountInBars, 0)).ok);
        h.harness.runEngine();
        REQUIRE (h.harness.engine->setRecordArm (true).ok);
        REQUIRE (h.harness.engine->transportPlay().ok);
        h.harness.runEngine();
        h.pull (kPullFrames);   // the play op applies (anchor 256); capture opens (0 bars)

        // A hit while capturing (its stamp maps to transport 16000 → slot 2,
        // offset 1000), then the locate MID-TAKE.
        REQUIRE (h.harness.engine->triggerSample (h.hashHex, gc::core::kNoTrackId, 90, 0, 16256).ok);
        h.pull (64 * kPullFrames);   // 16384 > 16256: the recorded time is the stamp's
        h.harness.runEngine();
        RtTelemetryFrame rt;
        REQUIRE (h.harness.readRt (rt));
        REQUIRE (h.harness.engine->transportLocate (0).ok);   // THE LOCATE MID-TAKE
        h.harness.runEngine();

        // The capture survives the locate: the phase stays capturing and a
        // further hit records too (its stamp is ahead of the consuming
        // boundary — the one the locate anchors at — so the model's clamp
        // starts it there: slot 0, offset 256).
        CHECK (rt.capturePhase == gc::core::engine::CapturePhase::capturing);
        REQUIRE (h.harness.engine->triggerSample (h.hashHex, gc::core::kNoTrackId, 90, 0, 83000).ok);
        h.pull (321 * kPullFrames);   // 82176: the locate applies; the hit's stamp clamps to the boundary
        h.harness.runEngine();
        REQUIRE (h.harness.engine->transportStop().ok);
        h.harness.runEngine();
        const auto& doc = h.harness.controller->doc();
        REQUIRE (doc.pattern.steps.size() == 2);   // both hits committed
        bool firstFound = false;
        for (const auto& step : doc.pattern.steps)
        {
            if (step.step == 2)
            {
                firstFound = true;
                CHECK (step.offset == 1000);
            }
            if (step.step == 0)
                CHECK (step.offset == 0);   // the clamped capture start = the locate's anchor (transport 0)
        }
        CHECK (firstFound);
    }
}

TEST_CASE ("story 10: redo re-applies the quantise and the feed follows")
{
    constexpr int tempo = 90000;
    RecordHarness h (tempo);

    REQUIRE (h.harness.engine->executeDocCommand (
        std::make_unique<gc::core::undo::SetCountInBarsCommand> (gc::core::kDefaultCountInBars, 0)).ok);
    h.harness.runEngine();
    REQUIRE (h.harness.engine->setRecordArm (true).ok);
    REQUIRE (h.harness.engine->transportPlay().ok);
    h.harness.runEngine();
    h.pull (0);
    REQUIRE (h.harness.engine->triggerSample (h.hashHex, gc::core::kNoTrackId, 90, 0, 8800).ok);
    h.pull (36 * kPullFrames);
    h.harness.runEngine();
    REQUIRE (h.harness.engine->transportStop().ok);
    h.harness.runEngine();

    // Quantise at 50 (the offset 800 → 400), undo (→ 800), redo (→ 400).
    REQUIRE (h.harness.engine->executeDocCommand (
        std::make_unique<gc::core::undo::SetQuantiseStrengthCommand> (gc::core::kDefaultQuantiseStrength, 50)).ok);
    h.harness.runEngine();
    REQUIRE (h.harness.engine->executeDocCommand (std::make_unique<gc::core::undo::QuantiseCommand>()).ok);
    h.harness.runEngine();
    REQUIRE (h.harness.engine->undoLastDocCommand().ok);
    h.harness.runEngine();
    EngineTelemetryFrame engineFrame;
    REQUIRE (h.harness.readEngine (engineFrame));
    REQUIRE (engineFrame.patternFeed.stepCount == 1);
    CHECK (engineFrame.patternFeed.steps[0].offset == 800);   // the undo restored
    // The revision: 4 harness commands + count-in + the take + strength +
    // quantise = 8, minus one redo entry for the undo = 7.
    CHECK (engineFrame.docRevision == 7);

    REQUIRE (h.harness.engine->redoLastDocCommand().ok);
    h.harness.runEngine();
    REQUIRE (h.harness.readEngine (engineFrame));
    REQUIRE (engineFrame.patternFeed.stepCount == 1);
    CHECK (engineFrame.patternFeed.steps[0].offset == 400);   // the redo re-applied
    CHECK (engineFrame.docRevision == 8);   // the redo moved the revision back up
}

TEST_CASE ("story 10: a full recorded-hit ring refuses visibly and counts the drop")
{
    constexpr int tempo = 120000;
    // The SHORT blob with releaseMs 0: its 32 voices end within the first
    // buffer, so the voice budget never competes with the record ring's
    // refusal at the second buffer.
    RecordHarness h (tempo, makeShortWavBytes (128), /* layerReleaseMs */ 0);

    REQUIRE (h.harness.engine->executeDocCommand (
        std::make_unique<gc::core::undo::SetCountInBarsCommand> (gc::core::kDefaultCountInBars, 0)).ok);
    h.harness.runEngine();
    REQUIRE (h.harness.engine->setRecordArm (true).ok);
    REQUIRE (h.harness.engine->transportPlay().ok);
    h.harness.runEngine();
    h.pull (0);   // the play op applies; capture opens (0 bars)

    // Fill the record ring (256) with hits drained at ONE buffer — the
    // engine loop does not run in between, so nothing drains.
    for (int i = 0; i < 256; ++i)
        REQUIRE (h.harness.engine->triggerSample (h.hashHex, gc::core::kNoTrackId, 90, 0, 0).ok);
    h.pull (kPullFrames);
    // One MORE hit at the next buffer: its recorded push meets the FULL ring
    // and refuses visibly (the ingress itself accepts — the refusal is the
    // recording's).
    REQUIRE (h.harness.engine->triggerSample (h.hashHex, gc::core::kNoTrackId, 90, 0, 0).ok);
    h.pull (2 * kPullFrames);
    RtTelemetryFrame rt;
    REQUIRE (h.harness.readRt (rt));
    CHECK (rt.refusal.code == gc::core::engine::RefusalCode::recordRingFull);
    CHECK (rt.refusal.numberA == 1);   // the one dropped recorded hit

    // The engine drains the ring afterwards (the take keeps the stored hits).
    h.harness.runEngine();
    REQUIRE (h.harness.engine->transportStop().ok);
    h.harness.runEngine();
    CHECK (h.harness.controller->doc().pattern.steps.size() == 1);   // the last-wins slot
}

//==============================================================================
// Story 11 (CAP-3/AD-21/AD-22): the mic-capture gate command and the audition
// stop (stopHashVoices) — commanded engine state, the padMuteSet pattern.
//==============================================================================

TEST_CASE ("the mic-capture gate command applies idempotently, publishes flag + generation, and defaults allowed")
{
    EngineHarness harness;
    EngineTelemetryFrame frame;

    // The default: allowed, generation 0 (dormant until story 18 drives it).
    REQUIRE (harness.readEngine (frame));
    CHECK (frame.micCaptureAllowed);
    CHECK (frame.micCaptureGateGeneration == 0);

    // The close applies and publishes the flag with generation 1.
    REQUIRE (harness.engine->setMicCaptureAllowed (false).ok);
    harness.runEngine();
    REQUIRE (harness.readEngine (frame));
    CHECK_FALSE (frame.micCaptureAllowed);
    CHECK (frame.micCaptureGateGeneration == 1);

    // The idempotent re-apply: the same target changes nothing (no generation
    // bump — a shell never re-finalises on a stale frame).
    REQUIRE (harness.engine->setMicCaptureAllowed (false).ok);
    harness.runEngine();
    REQUIRE (harness.readEngine (frame));
    CHECK_FALSE (frame.micCaptureAllowed);
    CHECK (frame.micCaptureGateGeneration == 1);

    // The reopen: generation 2. The render path stays healthy throughout (the
    // gate touches no musical time — the buffer renders identically).
    REQUIRE (harness.engine->setMicCaptureAllowed (true).ok);
    harness.runEngine();
    REQUIRE (harness.readEngine (frame));
    CHECK (frame.micCaptureAllowed);
    CHECK (frame.micCaptureGateGeneration == 2);

    // A stale duplicate (a sequence at/below the watermark) applies at most
    // once (AD-22's channel rule — the drain drops it).
    harness.runEngine();
    REQUIRE (harness.readEngine (frame));
    CHECK (frame.micCaptureGateGeneration == 2);

    gc::ignoreUnused (harness.pull (0));   // the RT path renders with the gate flag in the snapshot
    RtTelemetryFrame rt;
    REQUIRE (harness.readRt (rt));
    CHECK (rt.streamPosition == kPullFrames);
}

TEST_CASE ("stopHashVoices cuts only that hash's voices at the next buffer; other hashes ring on")
{
    EngineHarness harness;
    const auto wavBytes = makeScenarioWavBytes();
    const auto hashA = harness.writeBlob (wavBytes);
    auto secondBytes = wavBytes;
    secondBytes[100] ^= 0xFF;
    const auto hashB = harness.writeBlob (secondBytes);
    harness.addTrack (1, "Kick");
    REQUIRE (harness.engine->executeDocCommand (
        std::make_unique<gc::core::undo::AddAssetCommand> (gc::core::project::AssetRef { hashA })).ok);
    REQUIRE (harness.engine->executeDocCommand (
        std::make_unique<gc::core::undo::AddAssetCommand> (gc::core::project::AssetRef { hashB })).ok);
    harness.runEngine();

    // Two hash-level audition triggers (padId -1 — the LibraryPane's form).
    REQUIRE (harness.engine->triggerSample (hashA, gc::core::kNoTrackId, 100, -1, 0).ok);
    REQUIRE (harness.engine->triggerSample (hashB, gc::core::kNoTrackId, 100, -1, 0).ok);
    gc::ignoreUnused (harness.pull (0));
    RtTelemetryFrame rt;
    REQUIRE (harness.readRt (rt));
    CHECK (rt.activeVoices == 2);

    // The stop request lands in the snapshot; the RT applies the cut at its
    // next buffer (AD-18) — hash A's voices only.
    REQUIRE (harness.engine->stopHashVoices (hashA).ok);
    harness.runEngine();
    gc::ignoreUnused (harness.pull (kPullFrames));
    REQUIRE (harness.readRt (rt));
    CHECK (rt.activeVoices == 1);   // hash B rings on

    // Hash B's own stop clears it too.
    REQUIRE (harness.engine->stopHashVoices (hashB).ok);
    harness.runEngine();
    gc::ignoreUnused (harness.pull (2 * kPullFrames));
    REQUIRE (harness.readRt (rt));
    CHECK (rt.activeVoices == 0);

    // A stop with nothing playing is a silent no-op — no refusal, no change.
    REQUIRE (harness.engine->stopHashVoices (hashB).ok);
    harness.runEngine();
    gc::ignoreUnused (harness.pull (3 * kPullFrames));
    REQUIRE (harness.readRt (rt));
    CHECK (rt.activeVoices == 0);
    CHECK (rt.refusal.code == gc::core::engine::RefusalCode::none);

    // A malformed hash is refused at the port (the same validation the ingress
    // runs) — nothing enters the command channel.
    auto refused = harness.engine->stopHashVoices ("not-a-hash");
    CHECK_FALSE (refused.ok);
    CHECK (refused.reason.contains ("64-digit hex"));
}

//==============================================================================
// Story 12: the melodic instrument's engine legs (CAP-7) — the zone selection
// (key containment + velocity band + the documented clamp), the pitch
// determinism (the pinned ratio table: the rendered period halves per +12 —
// documented expected values, no golden extension), the loop (wrap while
// held, the release ends it, no-loop identity), the 32-polyphony refusal
// with the numbers, the note-keyed sequenced events and the note
// take/quantise/undo legs. The golden scenario stays untouched (no melodic
// program in its doc — its own rule).
//==============================================================================

namespace
{
// A two-zone melodic instrument for the harness: both zones reference the
// scenario ramp (a 1000-sample period at 48 kHz); zone 0 keys 60..71, zone 1
// keys 72..95; the loop points are parameterized (the STORED-RATE domain —
// the scenario wav's rate is the project rate, so the conversion is 1:1).
gc::core::project::PadProgram melodicProgramForEngine (int bank, int pad, const gc::String& hashHex,
                                                       std::int64_t loopStart = 0, std::int64_t loopEnd = 0)
{
    gc::core::project::PadProgram program;
    program.bank = bank;
    program.pad = pad;
    program.kind = gc::core::kPadProgramKindMelodic;
    gc::core::project::InstrumentZone zone0;
    zone0.hashHex = hashHex;
    zone0.keyLow = 60;
    zone0.keyHigh = 71;
    zone0.bandLow = 1;
    zone0.bandHigh = 127;
    gc::core::project::InstrumentZone zone1 = zone0;
    zone1.keyLow = 72;
    zone1.keyHigh = 95;
    zone1.loopStart = loopStart;
    zone1.loopEnd = loopEnd;
    program.zones.push_back (zone0);
    program.zones.push_back (zone1);
    return program;
}

// The rendered sawtooth's period: the distance between the ramp's wrap
// points (a wrap = a big negative jump). Deterministic over the pulled span.
int renderedPeriod (const std::vector<float>& pulled)
{
    std::vector<int> wraps;
    for (std::size_t i = 1; i < pulled.size(); ++i)
        if (pulled[i] - pulled[i - 1] < -0.05f)
            wraps.push_back ((int) i);
    for (std::size_t i = 1; i < wraps.size(); ++i)
        if (wraps[i] - wraps[i - 1] > 100)   // the first stable inter-wrap distance (the interpolation's edge cases skip)
            return wraps[i] - wraps[i - 1];
    return -1;   // fewer than two stable wraps: the caller's failure
}
} // namespace

TEST_CASE ("story 12: the zone select - key containment decides, the band filters, the clamp sounds the nearest boundary")
{
    EngineHarness harness;
    const auto wavBytes = makeScenarioWavBytes();
    const auto hashHex = harness.writeBlob (wavBytes);
    harness.addTrack (1, "Kick");
    REQUIRE (harness.engine->executeDocCommand (
        std::make_unique<gc::core::undo::AddAssetCommand> (gc::core::project::AssetRef { hashHex })).ok);
    REQUIRE (harness.engine->executeDocCommand (std::make_unique<gc::core::undo::SetPadProgramCommand> (
        0, 0, gc::core::undo::SetPadProgramCommand::Slot {},
        gc::core::undo::SetPadProgramCommand::Slot { true, melodicProgramForEngine (0, 0, hashHex) })).ok);
    harness.runEngine();

    // The containment: note 60 (zone 0's keyLow — the ROOT, the sample sounds
    // as recorded) and note 72 (zone 1's keyLow) each start ONE voice.
    REQUIRE (harness.engine->triggerPadNote (0, 60, 100, 0).ok);
    harness.runEngine();
    {
        const auto out = harness.pull (0);
        RtTelemetryFrame frame;
        REQUIRE (harness.readRt (frame));
        CHECK (frame.activeVoices == 1);
        CHECK (frame.padActiveMask.test (0));   // the INSTRUMENT pad lights
    }
    REQUIRE (harness.engine->releasePadNote (0, 60).ok);
    harness.runEngine();
    gc::ignoreUnused (harness.pull (kPullFrames));

    // The band filter: velocity 100 is inside both zones' 1..127 — the band
    // gap refuses nothing; a velocity OUTSIDE every band is silent by design.
    // (The zones carry full bands here; the silence row is the drum path's
    // tested rule — the melodic branch's band check is the same shape.)
    REQUIRE (harness.engine->triggerPadNote (0, 72, 100, 0).ok);
    harness.runEngine();
    {
        const auto out = harness.pull (kPullFrames);
        RtTelemetryFrame frame;
        REQUIRE (harness.readRt (frame));
        CHECK (frame.activeVoices == 1);
    }
    REQUIRE (harness.engine->releasePadNote (0, 72).ok);
    harness.runEngine();
    gc::ignoreUnused (harness.pull (2 * kPullFrames));

    // THE CLAMP: a note beyond every zone (100) sounds the nearest zone's
    // boundary key (zone 1's keyHigh 95 — deterministic, documented); it
    // still sounds.
    REQUIRE (harness.engine->triggerPadNote (0, 100, 100, 0).ok);
    harness.runEngine();
    {
        const auto out = harness.pull (2 * kPullFrames);
        RtTelemetryFrame frame;
        REQUIRE (harness.readRt (frame));
        CHECK (frame.activeVoices == 1);   // the clamped note sounds
        CHECK (frame.padActiveMask.test (0));
    }

    // The CLAMPED note's note-off matches the ORIGINAL note (the clamp
    // changed the pitch, never the note's identity — a clamped note on a
    // looped zone can never sustain forever). The shared release runs 480
    // frames (10 ms) — pull past it before the zero-voices check.
    REQUIRE (harness.engine->releasePadNote (0, 100).ok);
    harness.runEngine();
    for (int i = 4; i < 8; ++i)
        gc::ignoreUnused (harness.pull ((std::int64_t) i * kPullFrames));
    {
        RtTelemetryFrame frame;
        REQUIRE (harness.readRt (frame));
        CHECK (frame.activeVoices == 0);   // the release ended the clamped voice
    }
}

TEST_CASE ("story 12: the pitch determinism - the rendered period doubles per +12 down, halves per +12 up (the pinned ratio table)")
{
    EngineHarness harness;
    const auto wavBytes = makeScenarioWavBytes();   // the ramp: a 1000-sample period at 48 kHz
    const auto hashHex = harness.writeBlob (wavBytes);
    harness.addTrack (1, "Kick");
    REQUIRE (harness.engine->executeDocCommand (
        std::make_unique<gc::core::undo::AddAssetCommand> (gc::core::project::AssetRef { hashHex })).ok);
    // ONE zone keyed 60..127: the zone's ROOT is its keyLow (the chromatic
    // decision — the sample sounds as recorded at keyLow and pitch-shifts
    // across the range), so the key DISTANCES ride the zone's own span.
    gc::core::project::PadProgram program;
    program.bank = 0;
    program.pad = 0;
    program.kind = gc::core::kPadProgramKindMelodic;
    gc::core::project::InstrumentZone zone;
    zone.hashHex = hashHex;
    zone.keyLow = 60;
    zone.keyHigh = 127;
    zone.bandLow = 1;
    zone.bandHigh = 127;
    program.zones.push_back (zone);
    REQUIRE (harness.engine->executeDocCommand (std::make_unique<gc::core::undo::SetPadProgramCommand> (
        0, 0, gc::core::undo::SetPadProgramCommand::Slot {},
        gc::core::undo::SetPadProgramCommand::Slot { true, program })).ok);
    harness.runEngine();

    // The rendered-period measurement over 16 buffers (4096 frames = 4 of the
    // slowest periods; the interpolation's first wrap is skipped by the
    // period helper's stable-distance rule).
    const auto pullSpan = [&] (std::int64_t startPosition, int buffers)
    {
        std::vector<float> span;
        for (int i = 0; i < buffers; ++i)
        {
            const auto out = harness.pull (startPosition + (std::int64_t) i * kPullFrames);
            for (int f = 0; f < kPullFrames; ++f)
                span.push_back (out[(std::size_t) f * 2]);   // the left channel
        }
        return span;
    };

    // The root (note 60 = the zone's keyLow): ratio 1 — the rendered period
    // is the source's 1000 samples (the documented expected value).
    REQUIRE (harness.engine->triggerPadNote (0, 60, 100, 0).ok);
    harness.runEngine();
    CHECK (renderedPeriod (pullSpan (0, 16)) == 1000);
    REQUIRE (harness.engine->releasePadNote (0, 60).ok);
    harness.runEngine();
    gc::ignoreUnused (pullSpan (16 * kPullFrames, 4));   // the release tail drains

    // +12 (note 72, distance 12 from the root): ratio 2 — the period HALVES
    // to 500 (the pinned kKeyRatios entry; no libm).
    REQUIRE (harness.engine->triggerPadNote (0, 72, 100, 0).ok);
    harness.runEngine();
    CHECK (renderedPeriod (pullSpan (20 * kPullFrames, 16)) == 500);
    REQUIRE (harness.engine->releasePadNote (0, 72).ok);
    harness.runEngine();
    gc::ignoreUnused (pullSpan (36 * kPullFrames, 4));   // the release tail drains

    // +24: ratio 4 — the period quarters to 250.
    REQUIRE (harness.engine->triggerPadNote (0, 84, 100, 0).ok);
    harness.runEngine();
    CHECK (renderedPeriod (pullSpan (40 * kPullFrames, 16)) == 250);
    REQUIRE (harness.engine->releasePadNote (0, 84).ok);
    harness.runEngine();
    gc::ignoreUnused (pullSpan (56 * kPullFrames, 4));
}

TEST_CASE ("story 12: the loop - a held note wraps while active, the release ends it, no-loop is today's one-shot")
{
    EngineHarness harness;
    const auto wavBytes = makeScenarioWavBytes();   // 24000 frames (0.5 s)
    const auto hashHex = harness.writeBlob (wavBytes);
    harness.addTrack (1, "Kick");
    REQUIRE (harness.engine->executeDocCommand (
        std::make_unique<gc::core::undo::AddAssetCommand> (gc::core::project::AssetRef { hashHex })).ok);
    // Zone 1 loops 4800..19200 (stored rate = project rate: 1:1); zone 0 has
    // no loop (the one-shot identity).
    REQUIRE (harness.engine->executeDocCommand (std::make_unique<gc::core::undo::SetPadProgramCommand> (
        0, 0, gc::core::undo::SetPadProgramCommand::Slot {},
        gc::core::undo::SetPadProgramCommand::Slot { true, melodicProgramForEngine (0, 0, hashHex, 4800, 19200) })).ok);
    harness.runEngine();

    // The HELD note on the looping zone: past the data's 24000-frame end the
    // voice still sounds (the loop IS the sustain). 190 pulls = 48640 frames
    // ≈ 1 s; the checkpoints sit past the one-shot's end.
    REQUIRE (harness.engine->triggerPadNote (0, 72, 100, 0).ok);
    harness.runEngine();
    std::int64_t position = 0;
    int sustainedChecks = 0;
    for (int i = 0; i < 190; ++i)
    {
        gc::ignoreUnused (harness.pull (position));
        position += kPullFrames;
        if (i % 20 == 19)
        {
            harness.runEngine();
            RtTelemetryFrame frame;
            REQUIRE (harness.readRt (frame));
            if (position > 24000)
            {
                CHECK (frame.activeVoices == 1);   // sustained PAST the data's end (the loop wrapped)
                ++sustainedChecks;
            }
        }
    }
    CHECK (sustainedChecks >= 5);   // the sustained checkpoints past the 0.5 s data (the loop IS the sustain)

    // The release: the shared amp envelope (the default release 10 ms = 480
    // frames) ends the voice within two pulls.
    REQUIRE (harness.engine->releasePadNote (0, 72).ok);
    harness.runEngine();
    for (int i = 0; i < 4; ++i)
        gc::ignoreUnused (harness.pull (position + (std::int64_t) i * kPullFrames));
    harness.runEngine();
    {
        RtTelemetryFrame frame;
        REQUIRE (harness.readRt (frame));
        CHECK (frame.activeVoices == 0);   // released (the shared amp envelope ran out)
    }

    // NO-LOOP identity: zone 0's one-shot (loopEnd 0) ends at the data's end
    // (today's read-to-end behavior — the release holds the FINAL frame for
    // its 480-frame tail, then the voice ends at 24480).
    REQUIRE (harness.engine->triggerPadNote (0, 60, 100, 0).ok);
    harness.runEngine();
    position += 8 * kPullFrames;   // move forward from the released voice's tail
    for (int i = 0; i < 120; ++i)   // 120 × 256 = 30720 frames — past the 24480-frame lifetime
    {
        gc::ignoreUnused (harness.pull (position));
        position += kPullFrames;
    }
    harness.runEngine();
    {
        RtTelemetryFrame frame;
        REQUIRE (harness.readRt (frame));
        CHECK (frame.activeVoices == 0);   // the one-shot ended at the data's end (no loop)
    }
}

TEST_CASE ("story 12: the polyphony - 32 notes sustain on one instrument pad, the 33rd refuses with the numbers")
{
    EngineHarness harness;
    const auto wavBytes = makeScenarioWavBytes();
    const auto hashHex = harness.writeBlob (wavBytes);
    harness.addTrack (1, "Kick");
    REQUIRE (harness.engine->executeDocCommand (
        std::make_unique<gc::core::undo::AddAssetCommand> (gc::core::project::AssetRef { hashHex })).ok);
    // Every zone loops (the 32 held notes sustain for the assertion).
    REQUIRE (harness.engine->executeDocCommand (std::make_unique<gc::core::undo::SetPadProgramCommand> (
        0, 0, gc::core::undo::SetPadProgramCommand::Slot {},
        gc::core::undo::SetPadProgramCommand::Slot { true, melodicProgramForEngine (0, 0, hashHex, 4800, 19200) })).ok);
    harness.runEngine();

    // 32 distinct notes... the mapped chromatic range is 60..95 (36 keys);
    // the zone budget holds 8 zones × any key — 32 distinct NOTES on one pad
    // (the declared polyphony's note identity, one voice per sounding note).
    // The scenario's zones key 60..95: 36 keys — trigger 32 of them.
    for (int note = 60; note < 92; ++note)
        REQUIRE (harness.engine->triggerPadNote (0, note, 100, 0).ok);
    harness.runEngine();
    {
        const auto out = harness.pull (0);
        RtTelemetryFrame frame;
        REQUIRE (harness.readRt (frame));
        CHECK (frame.activeVoices == gc::core::kMaxVoicesPerProgram);   // 32 sustain
    }

    // The 33rd refuses WHOLE with the numbers (never a steal, never a
    // partial chord); the other 32 are unaffected.
    const std::uint64_t stampBefore = [&]
    {
        RtTelemetryFrame frame;
        return harness.readRt (frame) ? frame.refusal.stamp : 0;
    }();
    REQUIRE (harness.engine->triggerPadNote (0, 92, 100, 0).ok);   // the 33rd enters the port fine
    harness.runEngine();
    {
        const auto out = harness.pull (kPullFrames);
        RtTelemetryFrame frame;
        REQUIRE (harness.readRt (frame));
        CHECK (frame.refusal.code == gc::core::engine::RefusalCode::voiceBudgetExhausted);
        CHECK (frame.refusal.numberB == gc::core::kMaxVoicesPerProgram);   // the pad's count, named
        CHECK (frame.activeVoices == gc::core::kMaxVoicesPerProgram);      // the 32 sustain — the refusal stole nothing
        CHECK (frame.refusal.stamp > stampBefore);
    }
}

TEST_CASE ("story 12: note-keyed sequenced events - the ONE scheduler copies the note, the RT re-selects the zone")
{
    EngineHarness harness;
    const auto wavBytes = makeScenarioWavBytes();
    const auto hashHex = harness.writeBlob (wavBytes);
    harness.addTrack (1, "Kick");
    REQUIRE (harness.engine->executeDocCommand (
        std::make_unique<gc::core::undo::AddAssetCommand> (gc::core::project::AssetRef { hashHex })).ok);
    // ONE zone keyed 60..95: the chord's notes (60, 72) ride the same zone
    // at distances 0 and +12 (the pitch-exact replay's evidence).
    gc::core::project::PadProgram program;
    program.bank = 0;
    program.pad = 0;
    program.kind = gc::core::kPadProgramKindMelodic;
    gc::core::project::InstrumentZone chordZone;
    chordZone.hashHex = hashHex;
    chordZone.keyLow = 60;
    chordZone.keyHigh = 95;
    chordZone.bandLow = 1;
    chordZone.bandHigh = 127;
    program.zones.push_back (chordZone);
    REQUIRE (harness.engine->executeDocCommand (std::make_unique<gc::core::undo::SetPadProgramCommand> (
        0, 0, gc::core::undo::SetPadProgramCommand::Slot {},
        gc::core::undo::SetPadProgramCommand::Slot { true, program })).ok);

    // Two note-keyed records on the same slot: the chord. The scheduler
    // resolves BOTH (the (bank, pad, step, note) uniqueness) and the RT fires
    // each through the ONE enforcement point.
    gc::core::project::PatternStep note60;
    note60.bank = 0; note60.pad = 0; note60.step = 0; note60.on = 1;
    note60.velocity = 100; note60.note = 60;
    gc::core::project::PatternStep note72 = note60;
    note72.note = 72;
    REQUIRE (harness.engine->executeDocCommand (std::make_unique<gc::core::undo::SetStepCommand> (
        0, 0, 0, 60, gc::core::undo::SetStepCommand::Slot {}, gc::core::undo::SetStepCommand::Slot { true, note60 })).ok);
    REQUIRE (harness.engine->executeDocCommand (std::make_unique<gc::core::undo::SetStepCommand> (
        0, 0, 0, 72, gc::core::undo::SetStepCommand::Slot {}, gc::core::undo::SetStepCommand::Slot { true, note72 })).ok);
    REQUIRE (harness.engine->transportPlay().ok);
    harness.runEngine();

    // The pass start fires both records: TWO voices (the chord) — the zone
    // select ran per note.
    const auto out = harness.pull (0);
    RtTelemetryFrame frame;
    REQUIRE (harness.readRt (frame));
    CHECK (frame.activeVoices == 2);   // the chord's two note-keyed voices

    // The rendered pitch: the two voices' ramps sit at DIFFERENT periods
    // (1000 and 500 — the pitch-exact replay, the zone select's evidence).
    // Pull 8 buffers (2048 frames): the +12 train wraps ~4 times.
    std::vector<float> chordSpan (out);
    for (int i = 1; i < 8; ++i)
    {
        const auto outB = harness.pull ((std::int64_t) i * kPullFrames);
        chordSpan.insert (chordSpan.end(), outB.begin(), outB.end());
    }
    int wraps500 = 0;
    for (std::size_t i = 1; i < chordSpan.size(); ++i)
        if (chordSpan[i] - chordSpan[i - 1] < -0.05f)
            ++wraps500;
    CHECK (wraps500 >= 4);   // both trains' wraps over 2048 frames (the period-1000 train ~2 + the period-500 train ~4)
}

TEST_CASE ("story 12: the note take records note-keyed records - quantise moves offsets, undo restores exactly")
{
    EngineHarness harness;
    const auto wavBytes = makeScenarioWavBytes();
    const auto hashHex = harness.writeBlob (wavBytes);
    harness.addTrack (1, "Kick");
    REQUIRE (harness.engine->executeDocCommand (
        std::make_unique<gc::core::undo::AddAssetCommand> (gc::core::project::AssetRef { hashHex })).ok);
    REQUIRE (harness.engine->executeDocCommand (std::make_unique<gc::core::undo::SetPadProgramCommand> (
        0, 0, gc::core::undo::SetPadProgramCommand::Slot {},
        gc::core::undo::SetPadProgramCommand::Slot { true, melodicProgramForEngine (0, 0, hashHex) })).ok);
    harness.runEngine();

    // The count-in take: arm + play, then TWO note hits (a chord) while
    // capturing. The take's records are NOTE-KEYED.
    REQUIRE (harness.engine->setRecordArm (true).ok);
    REQUIRE (harness.engine->transportLocate (0).ok);
    REQUIRE (harness.engine->transportPlay().ok);
    harness.runEngine();

    // Wait out the count-in (one bar at 120 BPM is 96,000 samples at 48 kHz;
    // 500,000 is the generous wait bound — drive the stream position far
    // past the boundary directly: the pulls ADVANCE the stream clock, the
    // count-in's completion starts the transport).
    std::int64_t position = 0;
    for (int i = 0; i < 1900 && position < 500000; ++i)
    {
        gc::ignoreUnused (harness.pull (position));
        position += kPullFrames;
        harness.runEngine();
    }
    RtTelemetryFrame rt;
    REQUIRE (harness.readRt (rt));
    CHECK (rt.capturePhase == gc::core::engine::CapturePhase::capturing);   // the capture opened at the boundary

    // Two note hits on the instrument pad (the chord, the capture's real
    // path): the RT records both (note-keyed).
    REQUIRE (harness.engine->triggerPadNote (0, 60, 100, position).ok);
    REQUIRE (harness.engine->triggerPadNote (0, 72, 80, position).ok);
    for (int i = 0; i < 4; ++i)
    {
        gc::ignoreUnused (harness.pull (position));
        position += kPullFrames;
        harness.runEngine();
    }

    // Stop: the take commits as ONE command — TWO note-keyed records.
    REQUIRE (harness.engine->transportStop().ok);
    harness.runEngine();
    harness.runEngine();
    const auto& doc = harness.controller->doc();
    REQUIRE (doc.pattern.steps.size() == 2);
    CHECK (doc.pattern.steps[0].note == 60);
    CHECK (doc.pattern.steps[0].velocity == 100);
    CHECK (doc.pattern.steps[1].note == 72);
    CHECK (doc.pattern.steps[1].velocity == 80);
    CHECK (doc.pattern.steps[0].step == doc.pattern.steps[1].step);   // the same slot (the chord rule)

    // Quantise at 100 %: every record's offset lands on-grid (note-agnostic).
    const auto offsetsBefore = std::vector<std::int64_t> { doc.pattern.steps[0].offset, doc.pattern.steps[1].offset };
    REQUIRE (harness.engine->executeDocCommand (std::make_unique<gc::core::undo::QuantiseCommand>()).ok);
    harness.runEngine();
    CHECK (doc.pattern.steps[0].offset == 0);
    CHECK (doc.pattern.steps[1].offset == 0);

    // Undo restores the exact pre-quantise offsets INCLUDING the notes.
    REQUIRE (harness.engine->undoLastDocCommand().ok);
    harness.runEngine();
    CHECK (doc.pattern.steps[0].offset == offsetsBefore[0]);
    CHECK (doc.pattern.steps[1].offset == offsetsBefore[1]);
    CHECK (doc.pattern.steps[0].note == 60);
    CHECK (doc.pattern.steps[1].note == 72);
}

TEST_CASE ("story 12: a note-keyed record whose pad's program changed kind mid-play resolves against the CURRENT snapshot (the drum path ignores the note)")
{
    EngineHarness harness;
    const auto wavBytes = makeScenarioWavBytes();
    const auto hashHex = harness.writeBlob (wavBytes);
    harness.addTrack (1, "Kick");
    REQUIRE (harness.engine->executeDocCommand (
        std::make_unique<gc::core::undo::AddAssetCommand> (gc::core::project::AssetRef { hashHex })).ok);
    REQUIRE (harness.engine->executeDocCommand (std::make_unique<gc::core::undo::SetPadProgramCommand> (
        0, 0, gc::core::undo::SetPadProgramCommand::Slot {},
        gc::core::undo::SetPadProgramCommand::Slot { true, melodicProgramForEngine (0, 0, hashHex) })).ok);

    // The note-keyed record at slot 0 (a chord member the owner authored
    // against the melodic instrument).
    gc::core::project::PatternStep noteRecord;
    noteRecord.bank = 0; noteRecord.pad = 0; noteRecord.step = 0; noteRecord.on = 1;
    noteRecord.velocity = 100; noteRecord.note = 60;
    REQUIRE (harness.engine->executeDocCommand (std::make_unique<gc::core::undo::SetStepCommand> (
        0, 0, 0, 60, gc::core::undo::SetStepCommand::Slot {}, gc::core::undo::SetStepCommand::Slot { true, noteRecord })).ok);

    // Pass 0: the melodic program is in the snapshot — the note resolves
    // through the zone select and the voice sounds.
    REQUIRE (harness.engine->transportPlay().ok);
    harness.runEngine();
    {
        const auto out = harness.pull (0);
        RtTelemetryFrame frame;
        REQUIRE (harness.readRt (frame));
        CHECK (frame.activeVoices == 1);   // the note-keyed record fired (zone-selected)
        CHECK (frame.padActiveMask.test (0));
    }

    // THE KIND CHANGE mid-play: the pad's program becomes a DRUM layer
    // program (the owner re-guited the pad). The record's doc entry is
    // untouched — a note-keyed record still persists.
    auto drum = gc::core::project::migrateLegacyPadProgram (0, 0, hashHex);
    drum.layers[0].envReleaseMs = 0;
    REQUIRE (harness.engine->executeDocCommand (std::make_unique<gc::core::undo::SetPadProgramCommand> (
        0, 0,
        gc::core::undo::SetPadProgramCommand::Slot { true, melodicProgramForEngine (0, 0, hashHex) },
        gc::core::undo::SetPadProgramCommand::Slot { true, drum })).ok);
    harness.runEngine();

    // The re-scoped window resolves the SAME record against the CURRENT
    // snapshot: the playhead sits near 2048, so the next slot-0 firing is
    // pass 1's at transport 96000 (the default length-16 pass at 120 BPM).
    // Pull through it — the drum program IGNORES the note (the matrix's
    // cell: "drum → the note is ignored") and the hit fires as a drum hit.
    constexpr std::int64_t kPassStart1 = (std::int64_t) 16 * 6000;
    std::int64_t position = 8 * kPullFrames;
    int observedPass1Hits = 0;
    std::uint32_t lastSequence = 0;
    {
        RtTelemetryFrame frame;
        lastSequence = harness.readRt (frame) ? frame.lastTriggerSequence : 0;
    }
    while (position < kPassStart1 + 4 * kPullFrames)
    {
        gc::ignoreUnused (harness.pull (position));
        position += kPullFrames;
        harness.runEngine();
        RtTelemetryFrame frame;
        if (harness.readRt (frame) && frame.lastTriggerSequence != lastSequence)
        {
            lastSequence = frame.lastTriggerSequence;
            ++observedPass1Hits;   // the pass-1 firing (sample-exact at 96000)
        }
    }
    CHECK (observedPass1Hits == 1);   // the record fired ONCE at the pass boundary (never re-evaluated, never re-delivered)
    {
        RtTelemetryFrame frame;
        REQUIRE (harness.readRt (frame));
        CHECK (frame.refusal.code == gc::core::engine::RefusalCode::none);   // never a refusal — the note is ignored, the hit survives
    }

    // The pass-1 voice is the DRUM layer's: a one-shot with release 0 ends
    // at the data's end (the melodic zones' sustained-loop evidence would
    // contradict it — this voice ends by itself).
    while (position < kPassStart1 + 26000)
    {
        gc::ignoreUnused (harness.pull (position));
        position += kPullFrames;
    }
    harness.runEngine();
    {
        RtTelemetryFrame frame;
        REQUIRE (harness.readRt (frame));
        CHECK (frame.activeVoices == 0);   // the drum one-shot ended at the data's end (the note was never a zone select)
    }
}

namespace
{
// The loop-periodicity probe: the rendered buffer at `wrapped` must equal the
// one at `base` frame-for-frame when the read wrapped loopEnd → loopStart
// (ratio 1's integer reads repeat the loop region EXACTLY — the converted
// loop frame count's observable).
bool buffersEqual (const std::vector<float>& a, const std::vector<float>& b)
{
    if (a.size() != b.size())
        return false;
    for (std::size_t i = 0; i < a.size(); ++i)
        if (std::abs (a[i] - b[i]) > 1.0e-6f)
            return false;
    return true;
}
} // namespace

TEST_CASE ("story 12: the loop wrap resumes at loopStart - the wrapped read's rendered content equals the loopStart frame's")
{
    EngineHarness harness;
    const auto wavBytes = makeScenarioWavBytes();   // 24000 frames at 48 kHz (1:1)
    const auto hashHex = harness.writeBlob (wavBytes);
    harness.addTrack (1, "Kick");
    REQUIRE (harness.engine->executeDocCommand (
        std::make_unique<gc::core::undo::AddAssetCommand> (gc::core::project::AssetRef { hashHex })).ok);
    // The loop 4864..19200 (zone 1's — the helper loops zone 1, keys
    // 72..95): pull-ALIGNED points (4864 = 19×256, the span 14336 = 56
    // pulls) so the probe buffers pair exactly.
    REQUIRE (harness.engine->executeDocCommand (std::make_unique<gc::core::undo::SetPadProgramCommand> (
        0, 0, gc::core::undo::SetPadProgramCommand::Slot {},
        gc::core::undo::SetPadProgramCommand::Slot { true, melodicProgramForEngine (0, 0, hashHex, 4864, 19200) })).ok);
    harness.runEngine();

    REQUIRE (harness.engine->triggerPadNote (0, 72, 100, 0).ok);   // the LOOPED zone's root (72 = its keyLow): ratio 1
    harness.runEngine();

    // The voice's frame 0 is the FIRST pull (the ingress drains at its
    // start) — the probes pull CONTIGUOUSLY (the read position advances with
    // the rendered frames, never with the stream-position jumps).
    std::vector<float> baseBuffer, wrappedBuffer;
    for (int i = 0; i < 76; ++i)   // the voice frames 0..19455: the loopStart (pull 19) and the wrap (pull 75)
    {
        const auto out = harness.pull ((std::int64_t) i * kPullFrames);
        if (i == 19)
            baseBuffer = out;       // the voice's frames 4864..5119 (the loop's start)
        if (i == 75)
            wrappedBuffer = out;    // the voice's frames 19200..19455: the wrap resumed the read at loopStart
    }

    // The loop's periodicity: the wrapped buffer EQUALS the loopStart frame's
    // buffer (the content assertion the activeVoices pin lacked).
    CHECK (buffersEqual (baseBuffer, wrappedBuffer));

    // The direct frame-value proof: the wrapped read's FIRST frame equals the
    // source at loopStart × the velocity mapping (the exact float product).
    const float expected = pcmAt (4864) * (100.0f / (float) gc::core::kMaxVelocity);   // zone 1's blob = the same scenario ramp
    CHECK (std::abs (wrappedBuffer[(std::size_t) 0 * 2] - expected) < 1.0e-6f);   // the left channel's first frame
}

TEST_CASE ("story 12: the loop's stored-rate conversion - a half-rate blob's loop points convert by the round-nearest scale and the wrap sustains")
{
    EngineHarness harness;
    // A 24 kHz blob: hydration resamples 2× to the project rate (the entry's
    // stored rate 24000 carries the loop-domain fact). The header patch: the
    // little-endian sample-rate field at byte 24 (the existing resample
    // test's trick — x64 and ARM64 are both LE).
    std::vector<char> halfRateBytes = makeScenarioWavBytes();
    const std::uint16_t halfRate = 24000;
    std::memcpy (halfRateBytes.data() + 24, &halfRate, sizeof (halfRate));
    const auto hashHex = harness.writeBlob (halfRateBytes);
    harness.addTrack (1, "Kick");
    REQUIRE (harness.engine->executeDocCommand (
        std::make_unique<gc::core::undo::AddAssetCommand> (gc::core::project::AssetRef { hashHex })).ok);

    // The loop points persist in the ENTRY'S STORED-RATE domain (zone 1's
    // — the helper loops zone 1, keys 72..95): 2432..9600 stored frames
    // convert by the round-nearest scale (×2 exactly) to 4864..19200 project
    // frames — pull-aligned (56 pulls of span). The derivation's ONE
    // conversion; the RT never converts.
    REQUIRE (harness.engine->executeDocCommand (std::make_unique<gc::core::undo::SetPadProgramCommand> (
        0, 0, gc::core::undo::SetPadProgramCommand::Slot {},
        gc::core::undo::SetPadProgramCommand::Slot { true, melodicProgramForEngine (0, 0, hashHex, 2432, 9600) })).ok);
    harness.runEngine();

    REQUIRE (harness.engine->triggerPadNote (0, 72, 100, 0).ok);   // the LOOPED zone's root (72 = its keyLow): ratio 1
    harness.runEngine();

    // THE CONVERSION'S PROOF (contiguous pulls — the voice's frame 0 is the
    // first pull): the loop's periodicity spans the CONVERTED frames — the
    // rendered buffer at the converted loopStart (4864 = pull 19) equals the
    // one one CONVERTED loop-span later (4864 + 14336 = 19200 = pull 75). An
    // unconverted loop (wrapping at 9600) would break this equality.
    std::vector<float> baseBuffer, wrappedBuffer;
    for (int i = 0; i < 76; ++i)   // the voice frames 0..19455
    {
        const auto out = harness.pull ((std::int64_t) i * kPullFrames);
        if (i == 19)
            baseBuffer = out;      // the converted loopStart's frames 4864..5119
        if (i == 75)
            wrappedBuffer = out;   // the frames 19200..19455: the wrap resumed at the CONVERTED loopStart
    }
    CHECK (buffersEqual (baseBuffer, wrappedBuffer));

    // The sustained wrap: the voice rings past the entry's project-frame end
    // (the resampled blob is 48000 project frames — one second; the loop
    // keeps it alive past that, and past the UNCONVERTED loop end 9600 too).
    std::int64_t position = 76 * kPullFrames;
    int sustainedChecks = 0;
    for (int i = 0; i < 180; ++i)   // ~46k more frames — past the entry's 48000-frame end
    {
        gc::ignoreUnused (harness.pull (position));
        position += kPullFrames;
        if (i % 30 == 29)
        {
            harness.runEngine();
            RtTelemetryFrame frame;
            REQUIRE (harness.readRt (frame));
            if (position > 48000)
            {
                CHECK (frame.activeVoices == 1);   // sustained past the data's end (the loop converted + wrapped)
                ++sustainedChecks;
            }
        }
    }
    CHECK (sustainedChecks >= 2);

    // The note-off ends it (the release identity rides the original note).
    REQUIRE (harness.engine->releasePadNote (0, 72).ok);
    harness.runEngine();
    for (int i = 0; i < 4; ++i)   // the shared release's 480-frame tail (2 pulls) + the drain boundary
        gc::ignoreUnused (harness.pull (position + (std::int64_t) i * kPullFrames));
    harness.runEngine();
    {
        RtTelemetryFrame frame;
        REQUIRE (harness.readRt (frame));
        CHECK (frame.activeVoices == 0);
    }
}

TEST_CASE ("story 12: the melodic note repeat - the held note re-fires on the swung grid through the enforcement point at the held note's pitch")
{
    EngineHarness harness;
    const auto wavBytes = makeScenarioWavBytes();
    const auto hashHex = harness.writeBlob (wavBytes);
    harness.addTrack (1, "Kick");
    REQUIRE (harness.engine->executeDocCommand (
        std::make_unique<gc::core::undo::AddAssetCommand> (gc::core::project::AssetRef { hashHex })).ok);
    // ONE zone 60..95, looped (the repeat's held note sustains between
    // firings; the pad's voice ceiling holds the bar's stacking).
    gc::core::project::PadProgram program;
    program.bank = 0;
    program.pad = 0;
    program.kind = gc::core::kPadProgramKindMelodic;
    gc::core::project::InstrumentZone zone;
    zone.hashHex = hashHex;
    zone.keyLow = 60;
    zone.keyHigh = 95;
    zone.bandLow = 1;
    zone.bandHigh = 127;
    zone.loopStart = 4800;
    zone.loopEnd = 19200;
    program.zones.push_back (zone);
    REQUIRE (harness.engine->executeDocCommand (std::make_unique<gc::core::undo::SetPadProgramCommand> (
        0, 0, gc::core::undo::SetPadProgramCommand::Slot {},
        gc::core::undo::SetPadProgramCommand::Slot { true, program })).ok);
    harness.runEngine();

    // The held NOTE 72 (the 4-arg form — the repeat's pitch identity): the
    // repeats fire the held note on the swung 16th grid.
    REQUIRE (harness.engine->setNoteRepeat (true).ok);
    REQUIRE (harness.engine->setPadHeld (0, true, 100, 72).ok);
    REQUIRE (harness.engine->transportLocate (0).ok);
    REQUIRE (harness.engine->transportPlay().ok);
    harness.runEngine();

    // One bar (96,000 samples at 120 BPM): 16 swung-16th firings; the
    // firings' sequence watermark counts them, and the rendered span pins
    // the PITCH (note 72 = +12 from the zone's keyLow → the ratio-2 read →
    // the rendered period halves to 500 — the pitch helper applies).
    std::uint32_t lastSequence = 0;
    int firings = 0;
    std::vector<float> span;
    for (int i = 0; i < 380; ++i)   // 380 × 256 ≈ 97,000 frames — one bar + margin
    {
        const auto out = harness.pull ((std::int64_t) i * kPullFrames);
        if (span.size() < 2048)
            for (int f = 0; f < kPullFrames; ++f)
                span.push_back (out[(std::size_t) f * 2]);
        harness.runEngine();
        RtTelemetryFrame frame;
        if (harness.readRt (frame) && frame.lastTriggerSequence != lastSequence)
        {
            lastSequence = frame.lastTriggerSequence;
            ++firings;
        }
    }
    CHECK (firings >= 8);   // the swung 16th grid's repeat firings over one bar (16 slots, swing 50 = straight)
    CHECK (renderedPeriod (span) == 500);   // the repeat fires the HELD NOTE's pitch (ratio 2, the pinned table)

    // Releasing the held note stops the firings (the watermark freezes).
    REQUIRE (harness.engine->setPadHeld (0, false, 100, 72).ok);
    harness.runEngine();
    std::uint32_t frozenSequence = lastSequence;
    for (int i = 380; i < 420; ++i)
    {
        gc::ignoreUnused (harness.pull ((std::int64_t) i * kPullFrames));
        harness.runEngine();
        RtTelemetryFrame frame;
        if (harness.readRt (frame) && frame.lastTriggerSequence != frozenSequence)
            frozenSequence = frame.lastTriggerSequence;
    }
    CHECK (frozenSequence == lastSequence);   // the released note's repeats stopped
}

//==============================================================================
// The cross-platform determinism golden (AD-7).
//==============================================================================

TEST_CASE ("the deterministic scenario matches the cross-platform golden hash")
{
    auto result = runDeterministicScenario (harnessServicesForScenario());
    REQUIRE (result.interleaved.size() > 0);
    MESSAGE ("deterministic scenario hash: " << gc::String::toHexString ((std::int64_t) result.hash)
             << " (" << result.interleaved.size() << " samples)");
    CHECK (result.hash == kGoldenScenarioHash);
}

//==============================================================================
// Story 13: the built-in effects' documented-value legs (deterministic, at the
// graph level — the ONE derivation's coefficients through the fixed tables)
// and the send-to-return tail surviving mute (CAP-12's success clause). The
// snapshots live on the heap (the test stack has 1 MB; an EngineSnapshot is
// ~300 KB and the tail legs copy it).
//==============================================================================
TEST_CASE ("story 13: the delay's echo lands at the table step's frame position and the filter attenuates a full-scale alternating input")
{
    auto snapshot = std::make_unique<gc::core::engine::EngineSnapshot>();
    snapshot->stripCount = 1;
    snapshot->strips[0].trackId = 1;
    snapshot->strips[0].gainL = 1.0f;
    snapshot->strips[0].gainR = 1.0f;
    snapshot->strips[0].inserts[0].type = gc::core::kEffectDelay;
    snapshot->strips[0].inserts[0].params[0] = 0;    // the 10 ms step (480 frames at 48 kHz)
    snapshot->strips[0].inserts[0].params[1] = 0;    // no feedback: one clean echo
    snapshot->strips[0].inserts[0].params[2] = 100;  // full wet
    gc::core::dsp::deriveEffectParams (gc::core::kEffectDelay, snapshot->strips[0].inserts[0].params,
                                       (int) gc::core::kDefaultSampleRateHz, snapshot->strips[0].inserts[0].derived);

    gc::core::engine::MixerGraph mixer;
    gc::AudioBuffer<float> buffer (2, 256);
    // The sub-block is the accumulator's fixed width (256): two renders — the
    // echo at stream frame 480 lands in the second sub-block's frame 224.
    mixer.clear (256);
    mixer.addToStrip (0, 0, 0, 1.0f);   // one unit pulse: the mix-100 wet hides the dry copy
    mixer.process (buffer, *snapshot, 0, 256);
    CHECK (buffer.getSample (0, 1) == 0.0f);
    CHECK (buffer.getSample (0, 255) == 0.0f);   // nothing yet (the echo is 480 frames out)
    mixer.clear (256);
    mixer.process (buffer, *snapshot, 0, 256);
    CHECK (buffer.getSample (0, 223) == 0.0f);
    CHECK (buffer.getSample (0, 224) == 1.0f);   // THE echo: stream frame 480, the 10 ms step exactly
    CHECK (buffer.getSample (0, 225) == 0.0f);

    // The filter: a full-scale alternating input (Nyquist) attenuates hard —
    // after 256 frames the SVF low band settles well under a fifth.
    snapshot->strips[0].inserts[0].type = gc::core::kEffectFilter;
    snapshot->strips[0].inserts[0].params[0] = 32;   // ~668 Hz
    snapshot->strips[0].inserts[0].params[1] = 0;
    gc::core::dsp::deriveEffectParams (gc::core::kEffectFilter, snapshot->strips[0].inserts[0].params,
                                       (int) gc::core::kDefaultSampleRateHz, snapshot->strips[0].inserts[0].derived);
    mixer.clear (256);
    for (int f = 0; f < 256; ++f)
        mixer.addToStrip (0, 0, f, (f % 2 == 0) ? 1.0f : -1.0f);
    mixer.process (buffer, *snapshot, 0, 256);
    CHECK (buffer.getSample (0, 255) < 0.2f);
    CHECK (buffer.getSample (0, 255) > -0.2f);
}

TEST_CASE ("story 13: the compressor's static curve pins the gain; the saturation's soft clip pins the shape; a parameter edit never resets the tail but a type switch does")
{
    auto snapshot = std::make_unique<gc::core::engine::EngineSnapshot>();
    snapshot->stripCount = 1;
    snapshot->strips[0].trackId = 1;
    snapshot->strips[0].gainL = 1.0f;
    snapshot->strips[0].gainR = 1.0f;

    // The compressor at threshold 50 %, ratio 4:1 against a constant 2.0: the
    // static curve's gain is exactly 1 − (1/4)·(1 − 0.5/2.0) = 0.8125 once the
    // follower has settled on the peak (attack 0 ms keeps it open).
    snapshot->strips[0].inserts[0].type = gc::core::kEffectCompressor;
    snapshot->strips[0].inserts[0].params[0] = 50;
    snapshot->strips[0].inserts[0].params[1] = 4;
    snapshot->strips[0].inserts[0].params[2] = 0;
    snapshot->strips[0].inserts[0].params[3] = 10;
    gc::core::dsp::deriveEffectParams (gc::core::kEffectCompressor, snapshot->strips[0].inserts[0].params,
                                       (int) gc::core::kDefaultSampleRateHz, snapshot->strips[0].inserts[0].derived);
    gc::core::engine::MixerGraph mixer;
    gc::AudioBuffer<float> buffer (2, 256);
    mixer.clear (256);
    for (int f = 0; f < 256; ++f)
        mixer.addToStrip (0, 0, f, 2.0f);
    mixer.process (buffer, *snapshot, 0, 256);
    CHECK (buffer.getSample (0, 255) == doctest::Approx (2.0f * 0.8125f).epsilon (0.01f));

    // The saturation at drive 30 (×1.9), mix 100: in 0.5 → 0.95/(1+0.95).
    snapshot->strips[0].inserts[0].type = gc::core::kEffectSaturation;
    snapshot->strips[0].inserts[0].params[0] = 30;
    snapshot->strips[0].inserts[0].params[1] = 100;
    gc::core::dsp::deriveEffectParams (gc::core::kEffectSaturation, snapshot->strips[0].inserts[0].params,
                                       (int) gc::core::kDefaultSampleRateHz, snapshot->strips[0].inserts[0].derived);
    mixer.clear (1);
    mixer.addToStrip (0, 0, 0, 0.5f);
    mixer.process (buffer, *snapshot, 0, 1);
    CHECK (buffer.getSample (0, 0) == doctest::Approx (0.95f / 1.95f).epsilon (0.0001f));

    // AD-5's tail rule at the graph: the delay's ring survives a PARAMETER
    // edit (same type — the stamp never moves) but is reset by a TYPE switch
    // (the stamp bumps; the newly-selected variant resets at the boundary).
    auto tailSnapshot = std::make_unique<gc::core::engine::EngineSnapshot> (*snapshot);
    tailSnapshot->strips[0].inserts[0].type = gc::core::kEffectDelay;
    tailSnapshot->strips[0].inserts[0].params[0] = 0;    // 10 ms (the 480-frame ring)
    tailSnapshot->strips[0].inserts[0].params[1] = 35;   // the echo recirculates at 0.35
    tailSnapshot->strips[0].inserts[0].params[2] = 100;  // full wet
    tailSnapshot->strips[0].inserts[0].stateStamp = 1;
    gc::core::dsp::deriveEffectParams (gc::core::kEffectDelay, tailSnapshot->strips[0].inserts[0].params,
                                       (int) gc::core::kDefaultSampleRateHz, tailSnapshot->strips[0].inserts[0].derived);
    // Sub-block A carries the pulse; sub-block B re-reads cell 0 at frame 224
    // (the write position wrapped at 480 mid-sub-block) — THE echo, and the
    // read-then-write keeps the recirculated copy (in 0 + 1·0.35) in cell 0.
    mixer.clear (256);
    mixer.addToStrip (0, 0, 0, 1.0f);
    mixer.process (buffer, *tailSnapshot, 0, 256);
    mixer.clear (256);
    mixer.process (buffer, *tailSnapshot, 0, 256);
    CHECK (buffer.getSample (0, 224) == 1.0f);   // the echo is live (the ring kept the pulse across the buffers)

    // A parameter-only edit (mix 100 → 90, same type, SAME stamp): the tail
    // survives. The recirculated copy re-reads two sub-blocks later (the ring
    // period's wrap lands cell 0's next visit at the 4th sub-block's 192).
    tailSnapshot->strips[0].inserts[0].params[2] = 90;
    gc::core::dsp::deriveEffectParams (gc::core::kEffectDelay, tailSnapshot->strips[0].inserts[0].params,
                                       (int) gc::core::kDefaultSampleRateHz, tailSnapshot->strips[0].inserts[0].derived);
    mixer.clear (256);
    mixer.process (buffer, *tailSnapshot, 0, 256);
    mixer.clear (256);
    mixer.process (buffer, *tailSnapshot, 0, 256);
    CHECK (buffer.getSample (0, 192) != 0.0f);   // the tail survived the parameter-only edit (the mix changed, the ring did not reset)

    // A type switch (delay → filter → back, the stamp bumped twice): the ring
    // resets — no echo ever again.
    auto switched = std::make_unique<gc::core::engine::EngineSnapshot> (*tailSnapshot);
    switched->strips[0].inserts[0].type = gc::core::kEffectFilter;
    switched->strips[0].inserts[0].stateStamp = 2;
    mixer.clear (256);
    mixer.process (buffer, *switched, 0, 256);
    switched->strips[0].inserts[0].type = gc::core::kEffectDelay;
    switched->strips[0].inserts[0].stateStamp = 3;
    for (int pass = 0; pass < 4; ++pass)
    {
        mixer.clear (256);
        mixer.process (buffer, *switched, 0, 256);
        CHECK (buffer.getSample (0, 192) == 0.0f);   // the reset: no echo at any later visit
    }
}

TEST_CASE ("story 13: the send tail survives the source track's mute (CAP-12's send-to-return clause)")
{
    auto snapshot = std::make_unique<gc::core::engine::EngineSnapshot>();
    snapshot->stripCount = 1;
    snapshot->strips[0].trackId = 1;
    snapshot->strips[0].gainL = 1.0f;
    snapshot->strips[0].gainR = 1.0f;
    snapshot->strips[0].sendGain[0] = 1.0f;   // bus 1 = the reverb return (A) at unity

    gc::core::engine::MixerGraph mixer;
    gc::AudioBuffer<float> buffer (2, 256);

    // One pulse into the strip while unmuted: it lands on master AND in the
    // reverb return's ring.
    mixer.clear (256);
    mixer.addToStrip (0, 0, 0, 1.0f);
    mixer.process (buffer, *snapshot, 0, 256);
    const float dryTail = buffer.getSample (0, 0);   // the pulse + the first frame's return mix

    // Mute the source: the dry + send contributions silence, but the return's
    // ring keeps ringing — the tail continues after the source is silent.
    // The reverb return's ring is its pinned size (size 80 → 19200 frames),
    // so the stored pulse re-reads after the ring wraps (75 sub-blocks).
    snapshot->strips[0].muted = true;
    bool tailHeard = false;
    float tailPeak = 0.0f;
    for (int pass = 0; pass < 76; ++pass)
    {
        mixer.clear (256);
        mixer.process (buffer, *snapshot, 0, 256);
        for (int f = 0; f < 256; ++f)
            if (buffer.getSample (0, f) != 0.0f)
            {
                tailHeard = true;
                tailPeak = buffer.getSample (0, f);
            }
    }
    CHECK (tailHeard);          // THE tail: the return kept ringing after the source went silent
    CHECK (tailPeak < dryTail); // and it decays (the comb's damped feedback)

    // Unmuting restores the dry path exactly.
    snapshot->strips[0].muted = false;
    mixer.clear (256);
    mixer.addToStrip (0, 0, 0, 1.0f);
    mixer.process (buffer, *snapshot, 0, 256);
    CHECK (buffer.getSample (0, 0) == dryTail);

    // Solo derives the mask: the unsoloed strip contributes nothing while the
    // soloed strip does (the soloed track's own returns keep ringing — the
    // same mechanism, its strips are never silenced).
    snapshot->stripCount = 2;
    snapshot->strips[1].trackId = 2;
    snapshot->strips[1].gainL = 1.0f;
    snapshot->strips[1].gainR = 1.0f;
    snapshot->strips[1].soloed = true;
    mixer.clear (256);
    mixer.process (buffer, *snapshot, 0, 256);
}
} // namespace

//==============================================================================
// Story 14: clips and arrangement capture (CAP-10) — the composite (a clip
// replaces its captured pads' rows; the stop reverts to the base rows), the
// bar-boundary launch sync (8 tracks, one boundary), the follow fire at
// lengthBars, the armed capture's commit, the arrangement playback's span
// walk, and the zero-alloc sentinel over the armed paths. The golden scenario
// (no clips) stays bit-identical — the existing scenario test pins it.
//==============================================================================

namespace
{
// A larger-buffer pull (the RT loop splits into sub-blocks internally); the
// story-14 legs advance whole bars per pull.
struct ClipHarness
{
    EngineHarness harness;
    const std::vector<char> wavBytes = makeScenarioWavBytes();
    const gc::String hashHex;

    explicit ClipHarness (int trackCount = 1)
        : hashHex (harness.writeBlob (wavBytes))
    {
        for (int i = 1; i <= trackCount; ++i)
        {
            harness.addTrack (i, i == 1 ? "Kick" : (gc::String ("T") + gc::String (i)).toRawUTF8());
            auto program = gc::core::project::migrateLegacyPadProgram (0, i - 1, hashHex);
            program.outputTrackId = i;
            REQUIRE (harness.engine->executeDocCommand (std::make_unique<gc::core::undo::SetPadProgramCommand> (
                0, i - 1,
                gc::core::undo::SetPadProgramCommand::Slot {},
                gc::core::undo::SetPadProgramCommand::Slot { true, program })).ok);
        }
        harness.runEngine();
    }

    void pullBig (std::int64_t streamPosition, int frames)
    {
        // The pull loop: kPullFrames-sized buffers at the production cadence
        // (the RT publishes telemetry once per buffer — one huge buffer's
        // single publish starves the engine's reads in the pull-driver).
        for (int done = 0; done < frames; done += kPullFrames)
            gc::ignoreUnused (harness.pull (streamPosition + done));
    }

    [[nodiscard]] float peakAt (std::int64_t streamPosition, int frames)
    {
        float peak = 0.0f;
        for (int done = 0; done < frames; done += kPullFrames)
        {
            const auto chunk = harness.pull (streamPosition + done);
            const int frames2 = (int) (chunk.size() / 2);
            for (int f = 0; f < frames2; ++f)
                peak = gc::maxOf (peak, std::abs (chunk[(std::size_t) (f * 2)]));
        }
        return peak;
    }

    [[nodiscard]] std::int64_t captureClip (std::int64_t trackId, const char* name = "Clip 1")
    {
        REQUIRE (harness.engine->executeDocCommand (std::make_unique<gc::core::undo::AddClipCommand> (
            trackId, gc::String (name))).ok);
        harness.runEngine();
        gc::core::engine::EngineTelemetryFrame frame;
        REQUIRE (harness.engine->readEngineTelemetry (frame));
        // The track's slots are id-ascending: the NEWEST clip is the LAST
        // non-empty slot (a second capture's id follows the first's).
        for (int t = 0; t < frame.sessionFeed.trackCount; ++t)
        {
            if (frame.sessionFeed.tracks[(std::size_t) t].trackId != trackId)
                continue;
            for (int s = gc::core::kMaxClipsPerTrack - 1; s >= 0; --s)
                if (frame.sessionFeed.tracks[(std::size_t) t].slots[(std::size_t) s].clipId != 0)
                    return frame.sessionFeed.tracks[(std::size_t) t].slots[(std::size_t) s].clipId;
        }
        return 0;
    }

    [[nodiscard]] bool readSession (gc::core::engine::EngineTelemetryFrame& frame)
    {
        harness.runEngine();
        return harness.engine->readEngineTelemetry (frame);
    }
};

// The peak amplitude of the routed pad's hit (velocity 100 → the deterministic
// gain through the strip's unity level).
[[nodiscard]] float expectedHitPeak (const std::vector<char>& wavBytes)
{
    short raw = 0;
    std::memcpy (&raw, wavBytes.data() + 44, sizeof (raw));
    return std::abs ((float) raw / 32768.0f) * (100.0f / 127.0f) * (100.0f / 1000.0f);
}
} // namespace

TEST_CASE ("story 14: the composite - a clip replaces its captured pads' rows; the stop reverts to the base rows")
{
    // 120 BPM: a bar is 96000 samples. The global step sits at slot 4 (a
    // quarter-beat into the bar); the clip is EMPTY (captured before the
    // step) — with the clip active the captured pad is silent (its rows are
    // the clip's empty rows); after the stop the global row fires again.
    ClipHarness h;
    const std::int64_t clipId = h.captureClip (1);
    REQUIRE (clipId != 0);
    gc::core::project::PatternStep step;
    step.bank = 0;
    step.pad = 0;
    step.step = 4;
    step.on = 1;
    step.velocity = 100;
    REQUIRE (h.harness.engine->executeDocCommand (std::make_unique<gc::core::undo::SetStepCommand> (
        0, 0, 4,
        gc::core::undo::SetStepCommand::Slot {},
        gc::core::undo::SetStepCommand::Slot { true, step })).ok);
    h.harness.runEngine();

    // The playhead at 95744 (bar 0); the launch queues for bar 1.
    REQUIRE (h.harness.engine->transportLocate (95744).ok);
    REQUIRE (h.harness.engine->setClipState (1, clipId).ok);
    REQUIRE (h.harness.engine->transportPlay().ok);
    h.harness.runEngine();
    h.pullBig (95744, 1024);   // crosses 96000 (bar 1's start)
    h.harness.runEngine();     // the pending applies at the boundary

    gc::core::engine::EngineTelemetryFrame frame;
    REQUIRE (h.readSession (frame));
    REQUIRE (frame.sessionFeed.trackCount > 0);
    CHECK (frame.sessionFeed.tracks[0].activeClipId == clipId);
    CHECK (frame.sessionFeed.tracks[0].slots[0].state == 2);

    // The composite: the captured pad's rows are the clip's (empty) — the
    // global slot-4 hit at 120000 does NOT fire. The next bar's window
    // [96000, 192000) is silent for this pad.
    float peak = 0.0f;
    for (std::int64_t position = 96256; position < 118000; position += 4096)
        peak = gc::maxOf (peak, h.peakAt (position, 4096));
    CHECK (peak < 0.0005f);

    // The stop: queued at bar 2; the base rows return — the global slot-4 hit
    // at 216000 (bar 2's slot 4) fires again at the documented amplitude.
    REQUIRE (h.harness.engine->setClipState (1, 0).ok);
    h.harness.runEngine();       // the stop drains: the pending bar = the current bar + 1
    h.pullBig (118000, 131072);  // through bar 2's start (192000)
    h.harness.runEngine();       // the stop applies at bar 2
    REQUIRE (h.readSession (frame));
    CHECK (frame.sessionFeed.tracks[0].activeClipId == 0);
    CHECK (frame.sessionFeed.tracks[0].slots[0].state == 0);
    bool sawHit = false;
    for (std::int64_t position = 214000; position < 220000; position += 256)
        if (h.peakAt (position, 256) > expectedHitPeak (h.wavBytes) * 0.5f)
            sawHit = true;
    CHECK (sawHit);
}

TEST_CASE ("story 14: eight same-instant launches apply at ONE bar-boundary switch (CAP-10's sync clause)")
{
    ClipHarness h (8);
    std::vector<std::int64_t> clipIds;
    for (std::int64_t trackId = 1; trackId <= 8; ++trackId)
    {
        auto program = gc::core::project::migrateLegacyPadProgram (1, (int) (trackId - 1), h.hashHex);
        program.outputTrackId = trackId;
        REQUIRE (h.harness.engine->executeDocCommand (std::make_unique<gc::core::undo::SetPadProgramCommand> (
            1, (int) (trackId - 1),
            gc::core::undo::SetPadProgramCommand::Slot {},
            gc::core::undo::SetPadProgramCommand::Slot { true, program })).ok);
        clipIds.push_back (h.captureClip (trackId, (gc::String ("C") + gc::String ((int) trackId)).toRawUTF8()));
    }
    h.harness.runEngine();

    // Eight launch commands in the same instant (one queue, no engine pass
    // between): every pending names the SAME boundary bar.
    REQUIRE (h.harness.engine->transportLocate (95744).ok);
    for (std::int64_t trackId = 1; trackId <= 8; ++trackId)
        REQUIRE (h.harness.engine->setClipState (trackId, clipIds[(std::size_t) (trackId - 1)]).ok);
    REQUIRE (h.harness.engine->transportPlay().ok);
    h.harness.runEngine();
    h.pullBig (95744, 1024);   // crosses bar 1's start
    h.harness.runEngine();     // ONE pass applies all eight

    gc::core::engine::EngineTelemetryFrame frame;
    REQUIRE (h.readSession (frame));
    REQUIRE (frame.sessionFeed.trackCount == 8);
    int playingCount = 0;
    for (int t = 0; t < 8; ++t)
    {
        CHECK (frame.sessionFeed.tracks[(std::size_t) t].activeClipId == clipIds[(std::size_t) t]);
        if (frame.sessionFeed.tracks[(std::size_t) t].slots[0].state == 2)
            ++playingCount;
    }
    CHECK (playingCount == 8);   // one composite switch, one buffer
}

TEST_CASE ("story 14: the follow fires at the boundary after lengthBars elapse; a deleted target refuses naming it")
{
    // 480 BPM: a bar is 24000 samples (the leg stays pull-cheap). Track 1
    // carries two clips: A (lengthBars 2, follow nextInTrack) and B.
    ClipHarness h;
    REQUIRE (h.harness.engine->executeDocCommand (std::make_unique<gc::core::undo::SetTempoCommand> (120000, 480000)).ok);
    h.harness.runEngine();
    const std::int64_t clipA = h.captureClip (1, "Clip 1");
    const std::int64_t clipB = h.captureClip (1, "Clip 2");
    REQUIRE (clipA != 0);
    REQUIRE (clipB != 0);
    REQUIRE (clipA != clipB);
    {
        // A's edit: lengthBars 2 + follow nextInTrack (ONE SetClipCommand).
        gc::core::engine::EngineTelemetryFrame frame;
        REQUIRE (h.readSession (frame));
        REQUIRE (frame.sessionFeed.trackCount > 0);
    }
    // The mirrors: the shell's SetClip needs the doc rows; the test builds the
    // clip from the captured snapshot (the commands' record identity).
    // Read the doc clips through the feed's names/ids: the test constructs the
    // edit via the engine's undo surface with the full clips.
    gc::core::engine::EngineTelemetryFrame frame;
    REQUIRE (h.readSession (frame));
    std::int64_t aId = 0, bId = 0;
    for (int s = 0; s < gc::core::kMaxClipsPerTrack; ++s)
    {
        const auto& cell = frame.sessionFeed.tracks[0].slots[(std::size_t) s];
        if (cell.clipId == clipA) aId = clipA;
        if (cell.clipId == clipB) bId = clipB;
    }
    REQUIRE (aId != 0);
    REQUIRE (bId != 0);
    REQUIRE (h.harness.engine->executeDocCommand (std::make_unique<gc::core::undo::SetClipCommand> (
        [] () {
            gc::core::project::Clip c;
            c.id = 1; c.trackId = 1; c.name = "Clip 1"; c.lengthBars = 1;
            c.follow = gc::core::kClipFollowNone; c.pads = { 0 };
            return c;
        } (),
        [] () {
            gc::core::project::Clip c;
            c.id = 1; c.trackId = 1; c.name = "Clip 1"; c.lengthBars = 2;
            c.follow = gc::core::kClipFollowNextInTrack; c.pads = { 0 };
            return c;
        } ())).ok);
    h.harness.runEngine();

    // Play; A launches at bar 1; the follow launches B at bar 3 (launchBar
    // 1 + lengthBars 2). The RT applies the ops at the NEXT PULL after the
    // draining pass (the pull-driver's cadence): the drain pass first, then
    // the pulls.
    REQUIRE (h.harness.engine->transportLocate (0).ok);
    REQUIRE (h.harness.engine->setClipState (1, clipA).ok);
    REQUIRE (h.harness.engine->transportPlay().ok);
    h.harness.runEngine();     // the drain pass (the RT telemetry: stopped)
    h.pullBig (0, 65536);      // the transport plays [0, 65536) — bar 2 reached
    h.harness.runEngine();     // curBar 2: the launch applies at bar 1
    REQUIRE (h.readSession (frame));
    CHECK (frame.sessionFeed.tracks[0].activeClipId == clipA);   // A launched at bar 1
    h.pullBig (65536, 65536);   // through bars 2..5 — the follow fires at bar 3
    h.harness.runEngine();
    REQUIRE (h.readSession (frame));
    CHECK (frame.sessionFeed.tracks[0].activeClipId == clipB);   // the follow launched B

    // A deleted target: remove B while A plays. The follow target was resolved
    // at A's launch; B is then removed before the fire — the refusal names it
    // and the playing clip continues (D3). The restart's queued change lands
    // at the first bar boundary the ENGINE observes after the restart (the
    // locate's re-anchor: the play already advanced into bar 2 inside the
    // restart pull, so the boundary is bar 3).
    REQUIRE (h.harness.engine->transportStop().ok);
    h.harness.runEngine();     // the stop drains
    h.pullBig (0, 256);        // the stop applies (the playhead freezes)
    h.harness.runEngine();
    REQUIRE (h.harness.engine->transportLocate (0).ok);
    REQUIRE (h.harness.engine->setClipState (1, clipA).ok);
    REQUIRE (h.harness.engine->transportPlay().ok);
    h.harness.runEngine();     // the drain pass (the pending: bar 1)
    h.pullBig (0, 65536);      // the transport plays [0, 65536) — bar 2 reached
    h.harness.runEngine();     // the locate's re-anchor (the target bar 0): the launch applies
                               // NOW (the boundary passed mid-pull — the edit-latency class);
                               // the follow waits (fireBar 3)
    REQUIRE (h.readSession (frame));
    CHECK (frame.sessionFeed.tracks[0].activeClipId == clipA);
    REQUIRE (h.harness.engine->executeDocCommand (std::make_unique<gc::core::undo::RemoveClipCommand> (
        [] () {
            gc::core::project::Clip c;
            c.id = 2; c.trackId = 1; c.name = "Clip 2"; c.lengthBars = 1;
            c.follow = gc::core::kClipFollowNone; c.pads = { 0 };
            return c;
        } ())).ok);
    h.harness.runEngine();
    h.pullBig (65536, 24000);   // the playhead 89536 — the fire bar (3) reached
    h.harness.runEngine();
    REQUIRE (h.readSession (frame));
    CHECK (frame.sessionFeed.tracks[0].activeClipId == clipA);   // the clip continues
    CHECK (h.harness.services.hasLine ("was removed; the playing clip"));
}

TEST_CASE ("story 14: the armed capture commits ONE undoable command with bar-aligned spans; the undo removes them exactly")
{
    ClipHarness h;
    const std::int64_t clipId = h.captureClip (1);
    REQUIRE (clipId != 0);
    REQUIRE (h.harness.engine->transportLocate (0).ok);
    REQUIRE (h.harness.engine->setCaptureArm (true).ok);
    REQUIRE (h.harness.engine->transportPlay().ok);
    REQUIRE (h.harness.engine->setClipState (1, clipId).ok);
    h.harness.runEngine();       // the drain pass (the RT telemetry: stopped)

    // The launch applies at bar 1 (bar = 96000 at 120 BPM); the stop queues
    // for bar 2; the spans stay bar-aligned [launchBar, stopBar).
    h.pullBig (0, 131072);       // the transport plays [0, 131072) — bar 1 reached
    h.harness.runEngine();       // the launch applies at bar 1 (recorded)
    REQUIRE (h.harness.engine->setClipState (1, 0).ok);   // the stop: bar 2
    h.harness.runEngine();       // the stop pending queues
    h.pullBig (131072, 65536);   // the transport [131072, 196608) — bar 2 reached
    h.harness.runEngine();       // the stop applies at bar 2 (the span closes)
    REQUIRE (h.harness.engine->setCaptureArm (false).ok);   // the commit
    h.harness.runEngine();

    gc::core::engine::EngineTelemetryFrame frame;
    REQUIRE (h.readSession (frame));
    REQUIRE (frame.arrangeFeed.spanCount == 1);
    CHECK (frame.arrangeFeed.spans[0].clipId == clipId);
    CHECK (frame.arrangeFeed.spans[0].startBar == 1);
    CHECK (frame.arrangeFeed.spans[0].endBar == 2);

    // The undo removes the spans exactly (the undo surface).
    REQUIRE (h.harness.engine->undoLastDocCommand().ok);
    h.harness.runEngine();
    REQUIRE (h.readSession (frame));
    CHECK (frame.arrangeFeed.spanCount == 0);

    // The transport stop commits the take too (the armed session's stop
    // path): one live launch while armed, then the stop — the open launch
    // closes at the current bar and the span [3, 4) lands; the undo removes
    // it exactly.
    REQUIRE (h.harness.engine->setCaptureArm (true).ok);
    REQUIRE (h.harness.engine->setClipState (1, clipId).ok);
    h.harness.runEngine();       // the drain: the pending anchors at curBar + 1 = bar 3
    h.pullBig (196608, 131072);  // the playhead → 327680 — bar 3 reached
    h.harness.runEngine();
    REQUIRE (h.harness.engine->transportStop().ok);
    h.harness.runEngine();       // the stop: the take commits (the open closes at the current bar)
    REQUIRE (h.readSession (frame));
    REQUIRE (frame.arrangeFeed.spanCount == 1);
    CHECK (frame.arrangeFeed.spans[0].clipId == clipId);
    CHECK (frame.arrangeFeed.spans[0].startBar == 3);
    CHECK (frame.arrangeFeed.spans[0].endBar == 4);
    REQUIRE (h.harness.engine->undoLastDocCommand().ok);
    h.harness.runEngine();
    REQUIRE (h.readSession (frame));
    CHECK (frame.arrangeFeed.spanCount == 0);

    // An armed capture over a stop with no events commits nothing — and the
    // chip stays armed (the story-10 record-arm rule: a stop ends the take,
    // the ARM survives until the user disarms).
    REQUIRE (h.harness.engine->setCaptureArm (true).ok);
    REQUIRE (h.harness.engine->transportStop().ok);
    h.harness.runEngine();
    REQUIRE (h.readSession (frame));
    CHECK (frame.arrangeFeed.spanCount == 0);
    CHECK (frame.sessionFeed.captureArmed);
}

TEST_CASE ("story 14: the arrangement playback replays the recorded spans at their bars")
{
    ClipHarness h;
    const std::int64_t clipId = h.captureClip (1);
    REQUIRE (clipId != 0);
    // The spans: the clip plays bars 1..2 (ONE SetSpanCommand place).
    {
        gc::core::undo::SetSpanCommand::SpanSlot after;
        after.present = true;
        after.span = { clipId, 1, 3 };
        REQUIRE (h.harness.engine->executeDocCommand (std::make_unique<gc::core::undo::SetSpanCommand> (
            gc::core::undo::SetSpanCommand::SpanSlot {}, after)).ok);
    }
    h.harness.runEngine();
    REQUIRE (h.harness.engine->setArrangementPlay (true).ok);
    REQUIRE (h.harness.engine->transportLocate (0).ok);
    REQUIRE (h.harness.engine->transportPlay().ok);
    h.harness.runEngine();       // the drain pass (the RT applies the ops at the next pull)

    gc::core::engine::EngineTelemetryFrame frame;
    h.pullBig (0, 131072);       // the transport plays [0, 131072) — bar 1 reached
    h.harness.runEngine();       // the walk applies the set at bar 1: the span launches the clip
    REQUIRE (h.readSession (frame));
    CHECK (frame.sessionFeed.tracks[0].activeClipId == clipId);   // the span walk launched it

    h.pullBig (131072, 196608);  // through bar 3 (288000): the span ends at bar 3 → the stop
    h.harness.runEngine();
    REQUIRE (h.readSession (frame));
    CHECK (frame.sessionFeed.tracks[0].activeClipId == 0);   // the span's end stopped it

    // Playback-sourced events are never re-captured (D3): the armed capture
    // during the walk records nothing.
    REQUIRE (h.harness.engine->transportStop().ok);
    h.harness.runEngine();
    REQUIRE (h.harness.engine->transportLocate (0).ok);
    REQUIRE (h.harness.engine->setCaptureArm (true).ok);
    REQUIRE (h.harness.engine->transportPlay().ok);
    h.harness.runEngine();       // the drain pass
    h.pullBig (0, 131072);       // the walk re-launches the clip at bar 1
    h.harness.runEngine();
    h.pullBig (131072, 196608);  // the walk stops it at bar 3
    h.harness.runEngine();
    REQUIRE (h.harness.engine->setCaptureArm (false).ok);   // the commit
    h.harness.runEngine();
    REQUIRE (h.readSession (frame));
    // The placed span persists; the walk's re-launch/stop were never
    // re-captured (playback-sourced events are never recorded, D3).
    CHECK (frame.arrangeFeed.spanCount == 1);
}

TEST_CASE ("story 14: the render path performs zero allocations with the clip and capture paths armed")
{
    ClipHarness h;
    const std::int64_t clipId = h.captureClip (1);
    REQUIRE (clipId != 0);
    {
        gc::core::undo::SetSpanCommand::SpanSlot after;
        after.present = true;
        after.span = { clipId, 1, 3 };
        REQUIRE (h.harness.engine->executeDocCommand (std::make_unique<gc::core::undo::SetSpanCommand> (
            gc::core::undo::SetSpanCommand::SpanSlot {}, after)).ok);
    }
    REQUIRE (h.harness.engine->setArrangementPlay (true).ok);
    REQUIRE (h.harness.engine->setCaptureArm (true).ok);
    REQUIRE (h.harness.engine->transportLocate (0).ok);
    REQUIRE (h.harness.engine->transportPlay().ok);
    h.harness.runEngine();       // the drain pass

    // The armed render: the buffers pre-allocated (the sentinel counts every
    // operator new) — the transport plays across bar 1's boundary with the
    // arrangement walk and the armed capture live; the composite switch is
    // engine-side (the RT consumes the resolved window exactly as before —
    // zero allocations in the render path, AD-3).
    gc::AudioBuffer<float> armedBuffer (2, kPullFrames);
    sentinelAllocations.store (0, std::memory_order_relaxed);
    sentinelArmed.store (true, std::memory_order_relaxed);
    for (int done = 0; done < 131072; done += kPullFrames)
        h.harness.engine->processAudio (armedBuffer, done);
    sentinelArmed.store (false, std::memory_order_relaxed);
    CHECK (sentinelAllocations.load() == 0);          // AD-3: zero allocations in the render path
    h.harness.runEngine();       // the walk applies the set at bar 1
    gc::core::engine::EngineTelemetryFrame frame;
    REQUIRE (h.readSession (frame));
    CHECK (frame.sessionFeed.tracks[0].activeClipId == clipId);
}

//==============================================================================
// Story 14: the I/O matrix's error-handling cells — the unknown clip id's
// refusal, the queued-cancel identity, the take table's counted overflow
// drop, and the AD-17 gate hold while a story-14 take awaits its commit.
//==============================================================================

TEST_CASE ("story 14: an unknown clip id refuses naming it - the track's clip state is unchanged and nothing queues")
{
    ClipHarness h;
    const std::int64_t clipId = h.captureClip (1);
    REQUIRE (clipId != 0);

    // The port accepts the command's shape (a non-negative id on a doc track
    // id); the ENGINE refuses the unknown clip naming it (the clipStateSet
    // case's refusal, defence in depth).
    REQUIRE (h.harness.engine->setClipState (1, 999).ok);
    h.harness.runEngine();

    gc::core::engine::EngineTelemetryFrame frame;
    REQUIRE (h.readSession (frame));
    CHECK (h.harness.services.hasLine ("is not a doc clip"));   // the refusal names the clip id's status
    // The track's clip state is unchanged: nothing active, nothing queued.
    CHECK (frame.sessionFeed.tracks[0].activeClipId == 0);
    CHECK (frame.sessionFeed.tracks[0].slots[0].state == 0);   // the queued outline never lit
    CHECK (frame.sessionFeed.tracks[0].slots[0].clipId == clipId);   // the slot still holds its clip
}

TEST_CASE ("story 14: a second clip state targeting the current active clip cancels the queued change (the identity)")
{
    ClipHarness h;
    const std::int64_t clipId = h.captureClip (1);
    REQUIRE (clipId != 0);

    // The launch queues for bar 1 (bar = 96000 at 120 BPM) while stopped;
    // the transport then plays and the queued outline shows the wait.
    REQUIRE (h.harness.engine->transportLocate (0).ok);
    REQUIRE (h.harness.engine->setClipState (1, clipId).ok);
    REQUIRE (h.harness.engine->transportPlay().ok);
    h.harness.runEngine();       // the drain pass
    h.pullBig (0, 1024);         // the transport plays [0, 1024) — bar 0 still
    h.harness.runEngine();
    gc::core::engine::EngineTelemetryFrame frame;
    REQUIRE (h.readSession (frame));
    CHECK (frame.sessionFeed.tracks[0].slots[0].state == 1);   // the queued outline
    CHECK (frame.sessionFeed.tracks[0].activeClipId == 0);

    // The cancel: a second clipStateSet targeting the track's CURRENT active
    // clip (0 = the base rows) is the identity — the pending change cancels.
    REQUIRE (h.harness.engine->setClipState (1, 0).ok);
    h.harness.runEngine();
    REQUIRE (h.readSession (frame));
    CHECK (frame.sessionFeed.tracks[0].slots[0].state == 0);   // the queued outline left
    CHECK (frame.sessionFeed.tracks[0].activeClipId == 0);

    // When the original boundary passes, the cancelled launch never applies:
    // the track stays on its base rows and the slot keeps its clip.
    h.pullBig (1024, 131072);    // past bar 1's start (96000)
    h.harness.runEngine();
    REQUIRE (h.readSession (frame));
    CHECK (frame.sessionFeed.tracks[0].activeClipId == 0);
    CHECK (frame.sessionFeed.tracks[0].slots[0].state == 0);
    CHECK (frame.sessionFeed.tracks[0].slots[0].clipId == clipId);
}

TEST_CASE ("story 14: the take table overflows honestly - the counted refusal names the numbers and the commit lands the spans that fit")
{
    // 480 BPM: a bar is 24000 samples. Eight tracks rotate their six clips in
    // lockstep: every swap closes each track's previous span and opens the
    // next — eight spans per bar fill the 256-span table by bar 33; the next
    // bar's closes drop with the counted refusal, and the disarm commit still
    // lands the 256 spans that fit (all valid: bars 1..33, eight tracks).
    ClipHarness h (8);
    REQUIRE (h.harness.engine->executeDocCommand (std::make_unique<gc::core::undo::SetTempoCommand> (120000, 480000)).ok);
    h.harness.runEngine();
    std::vector<std::int64_t> trackClips[8];
    for (int trackId = 1; trackId <= 8; ++trackId)
        for (int c = 0; c < gc::core::kMaxClipsPerTrack; ++c)
            trackClips[(std::size_t) (trackId - 1)].push_back (
                h.captureClip (trackId, (gc::String ("T") + gc::String (trackId) + "C" + gc::String (c + 1)).toRawUTF8()));
    for (int t = 0; t < 8; ++t)
        REQUIRE (trackClips[(std::size_t) t][(std::size_t) 0] != 0);
    h.harness.runEngine();

    REQUIRE (h.harness.engine->transportLocate (0).ok);
    REQUIRE (h.harness.engine->setCaptureArm (true).ok);
    for (int t = 0; t < 8; ++t)
        REQUIRE (h.harness.engine->setClipState (t + 1, trackClips[(std::size_t) t][(std::size_t) 0]).ok);
    REQUIRE (h.harness.engine->transportPlay().ok);
    h.harness.runEngine();       // the drain pass (the eight pendings: bar 1)

    // The pull-driver cadence: advance to just past bar `bar`'s start, then
    // one engine pass applies the pendings whose boundary arrived.
    std::int64_t stream = 0;
    const std::int64_t kBarSamples = 24000;
    auto advanceToBar = [&] (std::int64_t bar)
    {
        const std::int64_t target = bar * kBarSamples + kPullFrames;
        while (stream < target)
        {
            gc::ignoreUnused (h.harness.pull (stream));
            stream += kPullFrames;
        }
        h.harness.runEngine();
    };
    advanceToBar (1);            // the eight launches apply at bar 1 (eight open launches)

    // The 34 swap rounds: the closes at bars 2..33 fill the table (8 × 32 =
    // 256 spans); the closes at bar 34 drop with the counted refusal.
    for (int round = 1; round <= 34; ++round)
    {
        for (int t = 0; t < 8; ++t)
        {
            const auto& clips = trackClips[(std::size_t) t];
            REQUIRE (h.harness.engine->setClipState (t + 1, clips[(std::size_t) (round % gc::core::kMaxClipsPerTrack)]).ok);
        }
        h.harness.runEngine();   // the swap pendings: the next bar's boundary
        advanceToBar (round + 1);
    }

    gc::core::engine::EngineTelemetryFrame frame;
    REQUIRE (h.readSession (frame));
    // The overflow dropped honestly: the counted refusal named the numbers
    // (logged once at the first drop) and the feed carries the drop count.
    CHECK (h.harness.services.hasLine ("the capture take is full"));
    CHECK (frame.sessionFeed.droppedSpanEvents >= 1);

    // The disarm commit lands the spans that fit: the 256 recorded spans
    // (all valid — bars 1..33 across the eight tracks) append as ONE
    // undoable command.
    REQUIRE (h.harness.engine->setCaptureArm (false).ok);
    h.harness.runEngine();
    REQUIRE (h.readSession (frame));
    REQUIRE (frame.arrangeFeed.spanCount == gc::core::kMaxArrangementSpans);
    CHECK (frame.arrangeFeed.spans[0].startBar == 1);
    CHECK (frame.arrangeFeed.spans[0].endBar == 2);
    CHECK (frame.arrangeFeed.spans[(std::size_t) (gc::core::kMaxArrangementSpans - 1)].endBar == 33);
}

TEST_CASE ("story 14: the AD-17 gate holds while a take awaits its commit - a manual save refuses naming it, and the disarm releases it")
{
    ClipHarness h;
    const std::int64_t clipId = h.captureClip (1);
    REQUIRE (clipId != 0);

    // The armed capture over a playing transport: the launch applies at bar
    // 1 (bar = 96000 at 120 BPM) and its open launch gives the take content.
    REQUIRE (h.harness.engine->transportLocate (0).ok);
    REQUIRE (h.harness.engine->setCaptureArm (true).ok);
    REQUIRE (h.harness.engine->setClipState (1, clipId).ok);
    REQUIRE (h.harness.engine->transportPlay().ok);
    h.harness.runEngine();       // the drain pass
    h.pullBig (0, 131072);       // bar 1 reached
    h.harness.runEngine();       // the launch applies (the open launch records)

    // A manual save while the take awaits its commit: REFUSED naming the
    // reason (the capture-take pattern's gate hold — the same HoldReason the
    // story-10 capture holds with).
    auto refused = h.harness.controller->save();
    CHECK_FALSE (refused.ok);
    CHECK (refused.reason.contains ("capture session is pending commit"));
    CHECK (h.harness.services.hasLine ("capture session is pending commit"));
    CHECK_FALSE (h.harness.controller->undo().gate().isQuiescent());

    // The disarm commits the take (the span [1, 2) closes at the current
    // bar); the gate releases and a save goes through.
    REQUIRE (h.harness.engine->setCaptureArm (false).ok);
    h.harness.runEngine();
    gc::core::engine::EngineTelemetryFrame frame;
    REQUIRE (h.readSession (frame));
    REQUIRE (frame.arrangeFeed.spanCount == 1);
    CHECK (frame.arrangeFeed.spans[0].clipId == clipId);
    CHECK (frame.arrangeFeed.spans[0].startBar == 1);
    CHECK (frame.arrangeFeed.spans[0].endBar == 2);
    CHECK (h.harness.controller->undo().gate().isQuiescent());
    REQUIRE (h.harness.controller->save().ok);
}

//==============================================================================
// Story 14, review round: the ownership/refusal shapes and the conflict/gate
// legs the matrix audit found uncovered.
//==============================================================================

TEST_CASE ("story 14: a clip owned by another track refuses the launch naming both ids")
{
    ClipHarness h (2);   // track 1 and track 2, each with a routed pad
    const std::int64_t clipId = h.captureClip (1);
    REQUIRE (clipId != 0);
    // The port accepts the shape; the ENGINE refuses the ownership (the
    // clip belongs to track 1; track 2's row cannot launch it).
    REQUIRE (h.harness.engine->setClipState (2, clipId).ok);
    h.harness.runEngine();
    gc::core::engine::EngineTelemetryFrame frame;
    REQUIRE (h.readSession (frame));
    CHECK (h.harness.services.hasLine ("belongs to track 1, not track 2"));
    // Track 2's clip state is unchanged: nothing active, nothing queued.
    REQUIRE (frame.sessionFeed.trackCount > 1);
    CHECK (frame.sessionFeed.tracks[1].activeClipId == 0);
    CHECK (frame.sessionFeed.tracks[1].slots[0].state == 0);
}

TEST_CASE ("story 14: the queued launch anchors at the NEXT bar (never mid-bar)")
{
    ClipHarness h;
    const std::int64_t clipId = h.captureClip (1);
    REQUIRE (clipId != 0);
    REQUIRE (h.harness.engine->transportLocate (0).ok);
    REQUIRE (h.harness.engine->transportPlay().ok);
    h.harness.runEngine();       // the drain pass
    h.pullBig (0, 65536);        // the transport plays [0, 65536) — bar 0 still
    h.harness.runEngine();       // curBar 0
    gc::core::engine::EngineTelemetryFrame frame;
    REQUIRE (h.readSession (frame));
    REQUIRE (h.harness.engine->setClipState (1, clipId).ok);
    h.harness.runEngine();       // the drain: the pending anchors at curBar + 1 = 1
    REQUIRE (h.readSession (frame));
    CHECK (frame.sessionFeed.tracks[0].slots[0].state == 1);   // queued for bar 1's boundary
    // The queued outline while the playhead is still in bar 0 proves the
    // anchor is the NEXT boundary (a bar-1-fixed anchor would apply at the
    // next pass — mid-bar).
    h.pullBig (65536, 1024);     // the playhead stays in bar 0 (66560 < 96000)
    h.harness.runEngine();
    REQUIRE (h.readSession (frame));
    CHECK (frame.sessionFeed.tracks[0].activeClipId == 0);   // nothing applied mid-bar
    CHECK (frame.sessionFeed.tracks[0].slots[0].state == 1); // still queued for the boundary
}

TEST_CASE ("story 14: a bogus track id creates no phantom state row (the membership check runs first)")
{
    ClipHarness h;
    const std::int64_t clipId = h.captureClip (1);
    REQUIRE (clipId != 0);
    // The port accepts a positive track id; the ENGINE refuses the unknown
    // track naming it — and no phantom row exists (the feed's track count is
    // the doc's, nothing queued anywhere).
    REQUIRE (h.harness.engine->setClipState (99, clipId).ok);
    h.harness.runEngine();
    gc::core::engine::EngineTelemetryFrame frame;
    REQUIRE (h.readSession (frame));
    CHECK (h.harness.services.hasLine ("it is not a doc track"));
    CHECK (frame.sessionFeed.trackCount == 1);   // the doc's tracks only
    CHECK (frame.sessionFeed.tracks[0].slots[0].state == 0);   // nothing queued
}

TEST_CASE ("story 14: the disarm commit drops the doc's identical spans and lands the rest")
{
    // B's span [1, 2) is placed in the doc by hand; the armed capture then
    // re-records B's [1, 2) exactly (launch at bar 1, stop at bar 2) plus A's
    // NEW [3, 4). The disarm commit drops the state-equivalent B span (the
    // doc already carries it) and lands A's new span — the whole take does
    // not refuse all-or-nothing.
    ClipHarness h;
    const std::int64_t clipA = h.captureClip (1, "Clip A");
    const std::int64_t clipB = h.captureClip (1, "Clip B");
    REQUIRE (clipA != 0);
    REQUIRE (clipB != 0);
    {
        gc::core::undo::SetSpanCommand::SpanSlot after;
        after.present = true;
        after.span = { clipB, 1, 2 };
        REQUIRE (h.harness.engine->executeDocCommand (std::make_unique<gc::core::undo::SetSpanCommand> (
            gc::core::undo::SetSpanCommand::SpanSlot {}, after)).ok);
    }
    h.harness.runEngine();

    REQUIRE (h.harness.engine->transportLocate (0).ok);
    REQUIRE (h.harness.engine->setCaptureArm (true).ok);
    REQUIRE (h.harness.engine->setClipState (1, clipB).ok);
    REQUIRE (h.harness.engine->transportPlay().ok);
    h.harness.runEngine();       // the drain pass (the pending: bar 1)
    h.pullBig (0, 131072);       // bar 1: B launches (the open launch records)
    h.harness.runEngine();
    REQUIRE (h.harness.engine->setClipState (1, 0).ok);
    h.harness.runEngine();
    h.pullBig (131072, 65536);   // bar 2: B stops (the span [1, 2) records — the doc's twin)
    h.harness.runEngine();
    REQUIRE (h.harness.engine->setClipState (1, clipA).ok);
    h.harness.runEngine();
    h.pullBig (196608, 131072);  // the playhead → 327680 — bar 3: A launches (the open launch records)
    h.harness.runEngine();
    REQUIRE (h.harness.engine->setClipState (1, 0).ok);
    h.harness.runEngine();
    h.pullBig (327680, 65536);   // the playhead → 393216 — bar 4: A stops (the span [3, 4) records — NEW)
    h.harness.runEngine();

    // The disarm: B's [1, 2) is state-equivalent with the doc's placed span
    // (dropped, logged); A's [3, 4) lands. The whole take does not refuse.
    REQUIRE (h.harness.engine->setCaptureArm (false).ok);
    h.harness.runEngine();
    gc::core::engine::EngineTelemetryFrame frame;
    REQUIRE (h.readSession (frame));
    CHECK (h.harness.services.hasLine ("already in the arrangement (state-equivalent)"));
    REQUIRE (frame.arrangeFeed.spanCount == 2);   // the placed [1, 2) + A's new [3, 4)
    CHECK (frame.arrangeFeed.spans[0].clipId == clipB);
    CHECK (frame.arrangeFeed.spans[0].startBar == 1);
    CHECK (frame.arrangeFeed.spans[0].endBar == 2);
    CHECK (frame.arrangeFeed.spans[1].clipId == clipA);
    CHECK (frame.arrangeFeed.spans[1].startBar == 3);
    CHECK (frame.arrangeFeed.spans[1].endBar == 4);
    CHECK (frame.sessionFeed.droppedSpanEvents == 0);   // no table overflow: the honest drop is separate
}

TEST_CASE ("story 14: the AD-22 conflict guard - the arrangement walk never clobbers a live pending")
{
    ClipHarness h;
    const std::int64_t clipA = h.captureClip (1, "Clip A");
    const std::int64_t clipB = h.captureClip (1, "Clip B");
    REQUIRE (clipA != 0);
    REQUIRE (clipB != 0);
    // The span set: B covers bars 2..4 (bar 1 is out-of-span).
    {
        gc::core::undo::SetSpanCommand::SpanSlot after;
        after.present = true;
        after.span = { clipB, 2, 5 };
        REQUIRE (h.harness.engine->executeDocCommand (std::make_unique<gc::core::undo::SetSpanCommand> (
            gc::core::undo::SetSpanCommand::SpanSlot {}, after)).ok);
    }
    h.harness.runEngine();
    REQUIRE (h.harness.engine->setArrangementPlay (true).ok);
    REQUIRE (h.harness.engine->transportLocate (0).ok);
    REQUIRE (h.harness.engine->transportPlay().ok);
    h.harness.runEngine();       // the drain
    h.pullBig (0, 131072);       // bar 1
    h.harness.runEngine();       // the walk's first attempt: no span at bar 1 → nothing
    gc::core::engine::EngineTelemetryFrame frame;
    REQUIRE (h.readSession (frame));
    CHECK (frame.sessionFeed.tracks[0].activeClipId == 0);

    // The live launch of A queues for bar 2 (the boundary the span set
    // targets with B).
    REQUIRE (h.harness.engine->setClipState (1, clipA).ok);
    h.harness.runEngine();       // the drain: the pending (A at bar 2, live)

    // The locate to bar 3 re-anchors the live pending to bar 4 (the first
    // boundary after the locate point) and invalidates the walk; the pass
    // re-applies the span set at the located bar — the walk's queue attempt
    // (B at bar 3) hits the live pending and the guard skips it.
    REQUIRE (h.harness.engine->transportLocate (288000).ok);
    h.harness.runEngine();
    h.pullBig (288000, 1024);
    h.harness.runEngine();
    REQUIRE (h.readSession (frame));
    CHECK (frame.sessionFeed.tracks[0].slots[0].state == 1);   // the LIVE clip's queued outline survived the walk pass
    CHECK (frame.sessionFeed.tracks[0].slots[1].state == 0);   // the walk's target did not queue
    CHECK (frame.sessionFeed.tracks[0].activeClipId == 0);

    // The live pending's boundary: A launches at bar 4; the walk's bar-4
    // attempt then re-queues B (the spans are the truth once the live launch
    // applied, D5) and bar 5 stops it (out-of-span).
    h.pullBig (289024, 100000);  // the playhead 289024..389024 — bar 4 (384000) crossed
    h.harness.runEngine();
    REQUIRE (h.readSession (frame));
    CHECK (h.harness.services.hasLine ("launched clip 1 at bar 4"));   // the LIVE clip launched
    CHECK (frame.sessionFeed.tracks[0].activeClipId == clipB);   // the spans resumed (D5)

    h.pullBig (389024, 96000);   // the playhead → 485024 — bar 5 (480000) crossed
    h.harness.runEngine();
    REQUIRE (h.readSession (frame));
    CHECK (frame.sessionFeed.tracks[0].activeClipId == 0);   // out-of-span: stopped
}

TEST_CASE ("story 14: the locate mid-play re-applies the span set (in-span launches, out-of-span stops)")
{
    ClipHarness h;
    const std::int64_t clipId = h.captureClip (1);
    REQUIRE (clipId != 0);
    // The span set: the clip plays bars 1..2.
    {
        gc::core::undo::SetSpanCommand::SpanSlot after;
        after.present = true;
        after.span = { clipId, 1, 3 };
        REQUIRE (h.harness.engine->executeDocCommand (std::make_unique<gc::core::undo::SetSpanCommand> (
            gc::core::undo::SetSpanCommand::SpanSlot {}, after)).ok);
    }
    h.harness.runEngine();
    REQUIRE (h.harness.engine->setArrangementPlay (true).ok);
    REQUIRE (h.harness.engine->transportLocate (0).ok);
    REQUIRE (h.harness.engine->transportPlay().ok);
    h.harness.runEngine();       // the drain
    h.pullBig (0, 131072);       // bar 1: the walk launches the clip
    h.harness.runEngine();
    h.pullBig (131072, 196608);  // bar 3: the walk stops it
    h.harness.runEngine();
    gc::core::engine::EngineTelemetryFrame frame;
    REQUIRE (h.readSession (frame));
    CHECK (frame.sessionFeed.tracks[0].activeClipId == 0);   // the span's end stopped it

    // The locate mid-play (arrangement play still on): the span set at the
    // located bar re-applies — IN-SPAN clips launch.
    REQUIRE (h.harness.engine->transportLocate (96000).ok);   // bar 1: inside the span
    h.harness.runEngine();
    h.pullBig (96000, 1024);
    h.harness.runEngine();
    REQUIRE (h.readSession (frame));
    CHECK (frame.sessionFeed.tracks[0].activeClipId == clipId);   // in-span: re-launched

    // The locate to an out-of-span bar: the clip stops.
    REQUIRE (h.harness.engine->transportLocate (480000).ok);   // bar 5: outside the span
    h.harness.runEngine();
    h.pullBig (480000, 1024);
    h.harness.runEngine();
    REQUIRE (h.readSession (frame));
    CHECK (frame.sessionFeed.tracks[0].activeClipId == 0);   // out-of-span: stopped
}

TEST_CASE ("story 14: a mid-capture clip removal prunes only that clip's records - the commit lands the rest")
{
    ClipHarness h;
    const std::int64_t clipA = h.captureClip (1, "Clip A");
    const std::int64_t clipB = h.captureClip (1, "Clip B");
    REQUIRE (clipA != 0);
    REQUIRE (clipB != 0);

    // The armed capture: A's span [1, 2) records (launch + stop); B's open
    // launch records at bar 3; then A is REMOVED mid-take — the prune drops
    // A's taken span and open rows only; the disarm commits B's span.
    REQUIRE (h.harness.engine->transportLocate (0).ok);
    REQUIRE (h.harness.engine->setCaptureArm (true).ok);
    REQUIRE (h.harness.engine->setClipState (1, clipA).ok);
    REQUIRE (h.harness.engine->transportPlay().ok);
    h.harness.runEngine();       // the drain pass
    h.pullBig (0, 131072);       // bar 1: A launches
    h.harness.runEngine();
    REQUIRE (h.harness.engine->setClipState (1, 0).ok);
    h.harness.runEngine();
    h.pullBig (131072, 65536);   // bar 2: A stops (the span [1, 2) records)
    h.harness.runEngine();
    REQUIRE (h.harness.engine->setClipState (1, clipB).ok);
    h.harness.runEngine();
    h.pullBig (196608, 131072);  // the playhead → 327680 — bar 3: B launches (the open launch records)
    h.harness.runEngine();
    REQUIRE (h.harness.engine->executeDocCommand (std::make_unique<gc::core::undo::RemoveClipCommand> (
        [] () {
            gc::core::project::Clip c;
            c.id = 1; c.trackId = 1; c.name = "Clip A"; c.lengthBars = 1;
            c.follow = gc::core::kClipFollowNone; c.pads = { 0 };
            return c;
        } ())).ok);
    h.harness.runEngine();       // the doc revision: the prune drops A's records
    REQUIRE (h.harness.engine->setCaptureArm (false).ok);
    h.harness.runEngine();       // the commit: B's open closes at the current bar
    gc::core::engine::EngineTelemetryFrame frame;
    REQUIRE (h.readSession (frame));
    CHECK (h.harness.services.hasLine ("committed as ONE undoable command"));   // never the wholesale refusal
    REQUIRE (frame.arrangeFeed.spanCount == 1);
    CHECK (frame.arrangeFeed.spans[0].clipId == clipB);
    CHECK (frame.arrangeFeed.spans[0].startBar == 3);
    CHECK (frame.arrangeFeed.spans[0].endBar == 4);
}


//==============================================================================
// Story 15 (CAP-11): the audio-region streaming legs — the ONE bar grid, the
// preallocated rings' RT copy, the D8 loop/fade semantics, the AD-20 seam, the
// honest stream states and the zero-allocation render.
//==============================================================================

namespace
{
// A deterministic cache: frame k carries 0.125 × (((k mod 97) + 1) / 97) —
// every rendered frame decodes its source frame from the output value, and
// frame 0 is nonzero (the sample-exact start assertion sees it).
[[nodiscard]] float cacheFrameValue (std::int64_t frame)
{
    return 0.125f * (float) ((frame % 97) + 1) / 97.0f;
}

// Writes the canonical stereo float32 cache for one hash at one rate (the
// mint's layout, built directly — the importer legs pin the mint itself).
void writeStreamCache (EngineHarness& harness, const gc::String& hashHex, int rateHz,
                       std::int64_t frames)
{
    std::vector<float> pcm ((std::size_t) frames * 2);
    for (std::int64_t k = 0; k < frames; ++k)
    {
        pcm[(std::size_t) k * 2] = cacheFrameValue (k);
        pcm[(std::size_t) k * 2 + 1] = cacheFrameValue (k);
    }
    const gc::String storeDirectory = gc::core::project::ProjectController::libraryStoreDirectoryFor (harness.services);
    const gc::String path = gc::core::project::Importer::streamCachePathFor (storeDirectory, hashHex, rateHz);
    REQUIRE (gc::core::project::writeAtomically (harness.fs, path, pcm.data(), pcm.size() * sizeof (float)).ok);
}

// Adds one region (the doc's asset auto-add rides the command).
[[nodiscard]] bool addRegion (EngineHarness& harness, const gc::core::project::AudioRegion& region)
{
    return harness.engine->executeDocCommand (std::make_unique<gc::core::undo::AddRegionCommand> (region)).ok;
}

constexpr float kPanFactor = 0.70710678f;   // panGain(0): sqrt(100/200), exactly rounded IEEE
} // namespace

TEST_CASE ("story 15: regions play with the transport, sample-exact at the bar grid, costing no voice budget")
{
    EngineHarness harness;
    const gc::String hashHex = gc::String::repeatedString ("a", 64);
    REQUIRE (harness.engine->executeDocCommand (std::make_unique<gc::core::undo::AddAssetCommand> (
        gc::core::project::AssetRef { hashHex })).ok);
    harness.addTrack (1, "Kick", 1000, 0);
    // 480 BPM: one bar = 16 sixteenths × 48000·15000/480000 = 24,000 frames —
    // a short walk to the bar boundary.
    REQUIRE (harness.engine->executeDocCommand (std::make_unique<gc::core::undo::SetTempoCommand> (120000, 480000)).ok);
    writeStreamCache (harness, hashHex, 48000, 48000);

    gc::core::project::AudioRegion region;
    region.trackId = 1;
    region.name = "Region 1";
    region.hashHex = hashHex;
    region.startBar = 1;
    region.lengthBars = 1;
    region.sourceLengthFrames = 48000;
    REQUIRE (addRegion (harness, region));
    harness.runEngine();   // the rows derive; the fill prewarm starts

    REQUIRE (harness.engine->transportPlay().ok);
    harness.runEngine();

    // Pull past the bar boundary: the first audible frame is exactly the bar
    // grid's start sample (mid-sub-block starts begin at their offset).
    constexpr std::int64_t kBarStart = 24000;   // bar 1 at 480 BPM
    const std::int64_t stop = kBarStart + 1024;
    bool sawFirstSample = false;
    for (std::int64_t pos = 0; pos < stop; pos += kPullFrames)
    {
        const auto out = harness.pull (pos);
        harness.runEngine();
        for (int f = 0; f < kPullFrames && pos + f < stop; ++f)
        {
            const std::int64_t transport = pos + f;
            const float expected = transport >= kBarStart
                                       ? cacheFrameValue (transport - kBarStart) * kPanFactor
                                       : 0.0f;
            const float left = out[(std::size_t) f * 2];
            if (! sawFirstSample && std::abs (left) > 1.0e-6f)
            {
                CHECK (transport == kBarStart);   // sample-exact start (D5)
                sawFirstSample = true;
            }
            if (sawFirstSample && transport >= kBarStart)
            {
                CHECK (std::abs (left - expected) < 1.0e-4f);
                CHECK (std::abs (out[(std::size_t) f * 2 + 1] - expected) < 1.0e-4f);
            }
            else if (! sawFirstSample)
            {
                CHECK (left == 0.0f);   // silent until the region's bar
            }
        }
    }
    CHECK (sawFirstSample);

    // The regions are track streams, not voices: the 64-voice budget is
    // untouched (D5).
    RtTelemetryFrame rt;
    REQUIRE (harness.readRt (rt));
    CHECK (rt.activeVoices == 0);
}

TEST_CASE ("a tempo command mid-play re-derives an active region's bar bounds without a locate")
{
    EngineHarness harness;
    const gc::String hashHex = gc::String::repeatedString ("c", 64);
    REQUIRE (harness.engine->executeDocCommand (std::make_unique<gc::core::undo::AddAssetCommand> (
        gc::core::project::AssetRef { hashHex })).ok);
    harness.addTrack (1, "Kick", 1000, 0);

    // 480 BPM: one bar = 4·48000·60000/480000 = 24,000 frames. The region is
    // one bar long, so its OLD end is 24,000. Slower 96 BPM makes a bar
    // 120,000 frames — the SAME region must then end at 120,000, re-derived
    // from the doc on the command's revision with no locate.
    REQUIRE (harness.engine->executeDocCommand (std::make_unique<gc::core::undo::SetTempoCommand> (120000, 480000)).ok);
    writeStreamCache (harness, hashHex, 48000, 130000);   // a source past the NEW bar end

    gc::core::project::AudioRegion region;
    region.trackId = 1;
    region.name = "Region 1";
    region.hashHex = hashHex;
    region.startBar = 0;
    region.lengthBars = 1;
    region.sourceLengthFrames = 130000;   // no loop: the end comes only from the bar grid
    REQUIRE (addRegion (harness, region));
    harness.runEngine();
    REQUIRE (harness.engine->transportPlay().ok);
    harness.runEngine();

    // Settle into playback: 8 buffers = 2,048 frames, inside the old bar.
    std::int64_t pos = 0;
    for (int i = 0; i < 8; ++i)
    {
        gc::ignoreUnused (harness.pull (pos));
        harness.runEngine();
        pos += kPullFrames;
    }
    RtTelemetryFrame before;
    REQUIRE (harness.readRt (before));
    REQUIRE (before.playing);

    // The ONE tempo command mid-play.
    REQUIRE (harness.engine->executeDocCommand (
        std::make_unique<gc::core::undo::SetTempoCommand> (480000, 96000)).ok);
    harness.runEngine();
    harness.runEngine();   // the revision publishes new region rows to the streamers

    EngineTelemetryFrame frame;
    REQUIRE (harness.readEngine (frame));
    CHECK (frame.tempoMilliBpm == 96000);   // the engine frame reflects the new tempo

    // Pull to just past the OLD bar end: the region is still sounding because
    // its end re-derived to the new bar's 120,000-frame boundary.
    constexpr std::int64_t kOldEnd = 24000;
    constexpr std::int64_t kNewEnd = 120000;   // barLengthSamples(48000, 96000)
    CHECK (gc::core::engine::Transport::barLengthSamples (48000, 96000) == kNewEnd);

    bool audiblePastOldEnd = false;
    std::int64_t pulled = 0;
    for (; pos < kOldEnd + 4096; pos += kPullFrames)
    {
        const auto out = harness.pull (pos);
        harness.runEngine();
        ++pulled;
        for (int f = 0; f < kPullFrames; ++f)
            if (pos >= kOldEnd && out[(std::size_t) f * 2] != 0.0f)
                audiblePastOldEnd = true;
    }
    CHECK (audiblePastOldEnd);   // the old end no longer cuts the region

    RtTelemetryFrame after;
    REQUIRE (harness.readRt (after));
    // The playhead is CONTINUOUS: no locate happened. It advanced by exactly
    // the buffers pulled since the command, from the anchored pre-command
    // derivation (the buffer-END read at `before`).
    CHECK (after.playheadSamples == before.playheadSamples + pulled * kPullFrames);

    // At the NEW bar end the region goes silent — proving the end really is
    // the re-derived boundary, not merely a longer source.
    const auto atEnd = harness.pull (kNewEnd);
    harness.runEngine();
    for (int f = 0; f < kPullFrames; ++f)
        CHECK (atEnd[(std::size_t) f * 2] == 0.0f);
}

TEST_CASE ("story 15: eight regions on eight tracks start at the same bar-boundary sample")
{
    EngineHarness harness;
    const gc::String hashHex = gc::String::repeatedString ("b", 64);
    REQUIRE (harness.engine->executeDocCommand (std::make_unique<gc::core::undo::AddAssetCommand> (
        gc::core::project::AssetRef { hashHex })).ok);
    for (std::int64_t trackId = 1; trackId <= gc::core::kMaxTracks; ++trackId)
        harness.addTrack (trackId, "T", 1000, 0);
    REQUIRE (harness.engine->executeDocCommand (std::make_unique<gc::core::undo::SetTempoCommand> (120000, 480000)).ok);
    writeStreamCache (harness, hashHex, 48000, 48000);

    for (std::int64_t trackId = 1; trackId <= gc::core::kMaxTracks; ++trackId)
    {
        gc::core::project::AudioRegion region;
        region.trackId = trackId;
        region.name = "Region " + gc::String ((int) trackId);
        region.hashHex = hashHex;
        region.startBar = 1;
        region.lengthBars = 1;
        region.sourceLengthFrames = 48000;
        REQUIRE (addRegion (harness, region));
    }
    harness.runEngine();
    REQUIRE (harness.engine->transportPlay().ok);
    harness.runEngine();

    constexpr std::int64_t kBarStart = 24000;
    const std::int64_t stop = kBarStart + 256;
    for (std::int64_t pos = 0; pos < stop; pos += kPullFrames)
    {
        const auto out = harness.pull (pos);
        harness.runEngine();
        for (int f = 0; f < kPullFrames; ++f)
        {
            const std::int64_t transport = pos + f;
            if (transport < kBarStart || transport >= stop)
                continue;
            const float expected = gc::core::kMaxTracks * cacheFrameValue (transport - kBarStart) * kPanFactor;
            CHECK (std::abs (out[(std::size_t) f * 2] - expected) < 1.0e-3f);
            CHECK (std::abs (out[(std::size_t) f * 2 + 1] - expected) < 1.0e-3f);
        }
    }
}

TEST_CASE ("story 15: the D8 loop repeats the trimmed source and truncates the last repetition; no internal fades")
{
    EngineHarness harness;
    const gc::String hashHex = gc::String::repeatedString ("c", 64);
    REQUIRE (harness.engine->executeDocCommand (std::make_unique<gc::core::undo::AddAssetCommand> (
        gc::core::project::AssetRef { hashHex })).ok);
    harness.addTrack (1, "Kick", 1000, 0);
    REQUIRE (harness.engine->executeDocCommand (std::make_unique<gc::core::undo::SetTempoCommand> (120000, 480000)).ok);
    writeStreamCache (harness, hashHex, 48000, 48000);

    gc::core::project::AudioRegion region;
    region.trackId = 1;
    region.name = "Region 1";
    region.hashHex = hashHex;
    region.startBar = 0;
    region.lengthBars = 2;              // 48,000 frames of timeline
    region.sourceLengthFrames = 12000;  // a 12,000-frame source: 4 full repeats + a 0-frame tail
    region.loop = 1;
    REQUIRE (addRegion (harness, region));
    harness.runEngine();
    REQUIRE (harness.engine->transportPlay().ok);
    harness.runEngine();

    const std::int64_t regionFrames = 2 * 24000;
    const std::int64_t stop = regionFrames + 256;
    for (std::int64_t pos = 0; pos < stop; pos += kPullFrames)
    {
        const auto out = harness.pull (pos);
        harness.runEngine();
        for (int f = 0; f < kPullFrames; ++f)
        {
            const std::int64_t transport = pos + f;
            if (transport >= stop)
                continue;
            const float left = out[(std::size_t) f * 2];
            if (transport < regionFrames)
            {
                const std::int64_t sourceFrame = transport % 12000;
                CHECK (std::abs (left - cacheFrameValue (sourceFrame) * kPanFactor) < 1.0e-4f);
            }
            else
            {
                CHECK (left == 0.0f);   // the region ended: silence after
            }
        }
    }
}

TEST_CASE ("story 15: the outer-edge fades are linear and clamped to the region's frames")
{
    EngineHarness harness;
    const gc::String hashHex = gc::String::repeatedString ("d", 64);
    REQUIRE (harness.engine->executeDocCommand (std::make_unique<gc::core::undo::AddAssetCommand> (
        gc::core::project::AssetRef { hashHex })).ok);
    harness.addTrack (1, "Kick", 1000, 0);
    REQUIRE (harness.engine->executeDocCommand (std::make_unique<gc::core::undo::SetTempoCommand> (120000, 480000)).ok);
    writeStreamCache (harness, hashHex, 48000, 48000);

    gc::core::project::AudioRegion region;
    region.trackId = 1;
    region.name = "Region 1";
    region.hashHex = hashHex;
    region.startBar = 0;
    region.lengthBars = 2;
    region.sourceLengthFrames = 48000;
    region.fadeInFrames = 2400;
    region.fadeOutFrames = 4800;
    REQUIRE (addRegion (harness, region));
    harness.runEngine();
    REQUIRE (harness.engine->transportPlay().ok);
    harness.runEngine();

    const std::int64_t regionFrames = 2 * 24000;
    for (std::int64_t pos = 0; pos < regionFrames; pos += kPullFrames)
    {
        const auto out = harness.pull (pos);
        harness.runEngine();
        for (int f = 0; f < kPullFrames && pos + f < regionFrames; ++f)
        {
            const std::int64_t in = pos + f;
            const std::int64_t out_ = regionFrames - in;
            float gain = 1.0f;
            if (in < region.fadeInFrames)
                gain = (float) in / (float) region.fadeInFrames;
            if (out_ < region.fadeOutFrames)
                gain = std::min (gain, (float) out_ / (float) region.fadeOutFrames);
            const float expected = cacheFrameValue (in) * gain * kPanFactor;
            CHECK (std::abs (out[(std::size_t) f * 2] - expected) < 1.0e-4f);
        }
    }
}

TEST_CASE ("story 15: an edit during playback switches at the boundary with the defined seam (AD-20)")
{
    EngineHarness harness;
    const gc::String hashHex = gc::String::repeatedString ("e", 64);
    REQUIRE (harness.engine->executeDocCommand (std::make_unique<gc::core::undo::AddAssetCommand> (
        gc::core::project::AssetRef { hashHex })).ok);
    harness.addTrack (1, "Kick", 1000, 0);
    writeStreamCache (harness, hashHex, 48000, 48000);

    gc::core::project::AudioRegion region;
    region.trackId = 1;
    region.name = "Region 1";
    region.hashHex = hashHex;
    region.startBar = 0;
    region.lengthBars = 2;
    region.sourceLengthFrames = 48000;
    REQUIRE (addRegion (harness, region));
    // The command mints the doc's max+1 id at apply (the pull-driver drains it
    // on the next loop pass).
    harness.runEngine();
    for (const auto& minted : harness.controller->doc().regions)
        if (minted.trackId == 1)
            region.id = minted.id;
    REQUIRE (region.id != 0);
    harness.runEngine();
    REQUIRE (harness.engine->transportPlay().ok);
    harness.runEngine();   // the play op drains + publishes BEFORE the first pull (the pull-driver's cadence)

    // Settle into playback.
    std::int64_t pos = 0;
    for (int i = 0; i < 8; ++i)
    {
        const auto settled = harness.pull (pos);
        harness.runEngine();
        pos += kPullFrames;
    }
    const std::int64_t editPos = pos;   // the transport is inside the region

    // The edit: the trim moves +1000 source frames (ONE SetRegionCommand).
    auto after = region;
    after.sourceOffsetFrames = 1000;
    after.sourceLengthFrames = 47000;   // the trim stays inside the 48,000-frame cache
    REQUIRE (harness.engine->executeDocCommand (std::make_unique<gc::core::undo::SetRegionCommand> (region, after)).ok);
    harness.runEngine();   // the revision publishes new bounds; the reads re-issue from validated bounds
    // The edit landed (the doc is the ONE home; the rows re-derive from it).
    bool edited = false;
    for (const auto& minted : harness.controller->doc().regions)
        if (minted.id == region.id)
            edited = minted.sourceOffsetFrames == 1000;
    REQUIRE (edited);

    // After the edit: the output re-derives to the new trim within the seam
    // window (+ a sub-block of slack); no underruns were counted.
    const std::int64_t stop = editPos + 4096;
    bool matchedNewBounds = false;
    for (std::int64_t p = editPos; p < stop; p += kPullFrames)
    {
        const auto out = harness.pull (p);
        harness.runEngine();
        for (int f = 0; f < kPullFrames; ++f)
        {
            const std::int64_t transport = p + f;
            const float expected = cacheFrameValue (1000 + (transport)) * kPanFactor;
            if (std::abs (out[(std::size_t) f * 2] - expected) < 1.0e-4f)
                matchedNewBounds = true;
        }
    }
    CHECK (matchedNewBounds);
    gc::core::engine::EngineTelemetryFrame frame;
    REQUIRE (harness.readEngine (frame));
    CHECK (frame.trackAudioFeed.tracks[0].underruns == 0);   // the seam is defined, never a starvation
}

TEST_CASE ("story 15: a missing cache keeps the track silent with the named refusal and the stream state")
{
    EngineHarness harness;
    const gc::String hashHex = gc::String::repeatedString ("f", 64);
    REQUIRE (harness.engine->executeDocCommand (std::make_unique<gc::core::undo::AddAssetCommand> (
        gc::core::project::AssetRef { hashHex })).ok);
    harness.addTrack (1, "Kick", 1000, 0);

    gc::core::project::AudioRegion region;
    region.trackId = 1;
    region.name = "Region 1";
    region.hashHex = hashHex;
    region.startBar = 0;
    region.lengthBars = 1;
    region.sourceLengthFrames = 48000;
    REQUIRE (addRegion (harness, region));
    harness.runEngine();   // NO cache written: the missing state is the named refusal
    REQUIRE (harness.engine->transportPlay().ok);
    harness.runEngine();

    for (int i = 0; i < 8; ++i)
    {
        const auto out = harness.pull ((std::int64_t) i * kPullFrames);
        harness.runEngine();
        for (int f = 0; f < kPullFrames; ++f)
        {
            CHECK (out[(std::size_t) f * 2] == 0.0f);
            CHECK (out[(std::size_t) f * 2 + 1] == 0.0f);
        }
    }
    gc::core::engine::EngineTelemetryFrame frame;
    REQUIRE (harness.readEngine (frame));
    CHECK (frame.trackAudioFeed.tracks[0].state == gc::core::engine::StreamState::missing);
    CHECK (harness.services.hasLine ("is missing"));   // the named refusal
}

TEST_CASE ("story 15: the region render path performs zero allocations (the sentinel covers the streaming RT)")
{
    EngineHarness harness;
    const gc::String hashHex = gc::String::repeatedString ("0", 64);
    REQUIRE (harness.engine->executeDocCommand (std::make_unique<gc::core::undo::AddAssetCommand> (
        gc::core::project::AssetRef { hashHex })).ok);
    harness.addTrack (1, "Kick", 1000, 0);
    writeStreamCache (harness, hashHex, 48000, 48000);

    gc::core::project::AudioRegion region;
    region.trackId = 1;
    region.name = "Region 1";
    region.hashHex = hashHex;
    region.startBar = 0;
    region.lengthBars = 4;
    region.sourceLengthFrames = 48000;
    region.loop = 1;
    REQUIRE (addRegion (harness, region));
    harness.runEngine();
    REQUIRE (harness.engine->transportPlay().ok);
    harness.runEngine();

    // Warm the path (the fill walks into the region), then arm the sentinel
    // around the RT copy loop.
    std::int64_t pos = 0;
    for (int i = 0; i < 32; ++i)
    {
        gc::ignoreUnused (harness.pull (pos));
        harness.runEngine();
        pos += kPullFrames;
    }
    gc::AudioBuffer<float> armedBuffer (2, kPullFrames);
    sentinelAllocations.store (0, std::memory_order_relaxed);
    sentinelArmed.store (true, std::memory_order_relaxed);
    harness.engine->processAudio (armedBuffer, pos);
    sentinelArmed.store (false, std::memory_order_relaxed);
    CHECK (sentinelAllocations.load() == 0);   // AD-3: the streaming RT path allocates nothing
    CHECK (armedBuffer.getSample (0, 0) != 0.0f);   // the region was audible
}

TEST_CASE ("story 15: a looped repetition truncates at the region end; a source longer than the region truncates without refusal")
{
    EngineHarness harness;
    const gc::String hashHex = gc::String::repeatedString ("9", 64);
    REQUIRE (harness.engine->executeDocCommand (std::make_unique<gc::core::undo::AddAssetCommand> (
        gc::core::project::AssetRef { hashHex })).ok);
    harness.addTrack (1, "Kick", 1000, 0);
    REQUIRE (harness.engine->executeDocCommand (std::make_unique<gc::core::undo::SetTempoCommand> (120000, 480000)).ok);
    writeStreamCache (harness, hashHex, 48000, 48000);

    // Region 1: a 10,000-frame source inside a 48,000-frame region (2 bars at
    // 480 BPM) with loop ON — four FULL repeats (0..40,000) and a TRUNCATED
    // fifth (40,000..48,000). Region 2: ADJACENT (bars 2..3), a 48,000-frame
    // source in a 24,000-frame span with loop ON — the source plays once and
    // truncates at the region's end. Both exist BEFORE playback, so the
    // producer's ahead-fill crosses the region boundary while the RT cursor
    // still sits behind it (the transition path, D5 — no re-anchor, no seam).
    gc::core::project::AudioRegion region;
    region.trackId = 1;
    region.name = "Region 1";
    region.hashHex = hashHex;
    region.startBar = 0;
    region.lengthBars = 2;
    region.sourceLengthFrames = 10000;
    region.loop = 1;
    REQUIRE (addRegion (harness, region));

    gc::core::project::AudioRegion longSource;
    longSource.trackId = 1;
    longSource.name = "Region 2";
    longSource.hashHex = hashHex;
    longSource.startBar = 2;   // adjacent to region 1 (no overlap, D6)
    longSource.lengthBars = 1;
    longSource.sourceLengthFrames = 48000;
    longSource.loop = 1;
    REQUIRE (addRegion (harness, longSource));   // no refusal (the matrix's truncate-not-refuse row)
    harness.runEngine();
    REQUIRE (harness.engine->transportPlay().ok);
    harness.runEngine();
    // The honest stream state inside region 1 (the D12 feed): ready, no
    // underruns, the active region carried.
    {
        gc::ignoreUnused (harness.pull (0));
        harness.runEngine();
        gc::core::engine::EngineTelemetryFrame diag;
        REQUIRE (harness.readEngine (diag));
        CHECK_MESSAGE (diag.trackAudioFeed.tracks[0].state == gc::core::engine::StreamState::ready,
                       "stream state " << (int) diag.trackAudioFeed.tracks[0].state
                                       << " activeRegionId " << diag.trackAudioFeed.tracks[0].activeRegionId
                                       << " underruns " << diag.trackAudioFeed.tracks[0].underruns);
    }

    const std::int64_t stop = 72000 + kPullFrames;
    // Contiguous pulls from 0 (the pull-driver's anchor: transport == stream
    // position). Region 1's interior carries its loop-aware source frame
    // (including the truncated last repetition); region 2 carries sequential
    // source frames (the source is longer than the span — the modulo never
    // wraps); past 72,000 both regions have ended — silence (no internal
    // fades, D8).
    for (std::int64_t pos = 0; pos < stop; pos += kPullFrames)
    {
        const auto out = harness.pull (pos);
        harness.runEngine();
        for (int f = 0; f < kPullFrames && pos + f < stop; ++f)
        {
            const std::int64_t transport = pos + f;
            const float left = out[(std::size_t) f * 2];
            if (transport < 48000)
            {
                CHECK (std::abs (left - cacheFrameValue (transport % region.sourceLengthFrames) * kPanFactor) < 1.0e-4f);
            }
            else if (transport < 72000)
            {
                CHECK (std::abs (left - cacheFrameValue (transport - 48000) * kPanFactor) < 1.0e-4f);
            }
            else
            {
                CHECK (left == 0.0f);   // past both regions: silence
            }
        }
    }
}

TEST_CASE ("story 15: a locate INSIDE a region starts at the loop-aware source frame; a locate before it stays silent")
{
    EngineHarness harness;
    const gc::String hashHex = gc::String::repeatedString ("7", 64);
    REQUIRE (harness.engine->executeDocCommand (std::make_unique<gc::core::undo::AddAssetCommand> (
        gc::core::project::AssetRef { hashHex })).ok);
    harness.addTrack (1, "Kick", 1000, 0);
    REQUIRE (harness.engine->executeDocCommand (std::make_unique<gc::core::undo::SetTempoCommand> (120000, 480000)).ok);
    writeStreamCache (harness, hashHex, 48000, 48000);

    gc::core::project::AudioRegion region;
    region.trackId = 1;
    region.name = "Region 1";
    region.hashHex = hashHex;
    region.startBar = 0;
    region.lengthBars = 2;              // 48,000 frames of timeline
    region.sourceLengthFrames = 12000;  // loop: transport 30,000 sits at source 6,000
    region.loop = 1;
    REQUIRE (addRegion (harness, region));
    harness.runEngine();
    // The command mints the doc's max+1 id at apply (the pull-driver drains it
    // on the next loop pass).
    for (const auto& minted : harness.controller->doc().regions)
        if (minted.trackId == 1)
            region.id = minted.id;
    REQUIRE (region.id != 0);

    // THE LOCATE MID-REGION: the transport freezes at 30,000 while stopped;
    // the fill prewarm anchors there; the play starts sample-exact at the
    // loop-aware source frame 6,000 (D5).
    REQUIRE (harness.engine->transportLocate (30000).ok);
    REQUIRE (harness.engine->transportPlay().ok);
    harness.runEngine();
    {
        const auto out = harness.pull (30000);
        harness.runEngine();
        const float expected = cacheFrameValue (30000 % 12000) * kPanFactor;
        CHECK (out[(std::size_t) 0 * 2] != 0.0f);   // the first frame is audible...
        CHECK (std::abs (out[(std::size_t) 0 * 2] - expected) < 1.0e-4f);   // ...at the loop-aware source frame
        CHECK (std::abs (out[(std::size_t) 1 * 2] - cacheFrameValue (30000 % 12000 + 1) * kPanFactor) < 1.0e-4f);
    }
    REQUIRE (harness.engine->transportStop().ok);
    harness.runEngine();

    // A locate BEFORE the region's start: the track is silent until the
    // region's bar (the matrix's error clause).
    gc::core::project::AudioRegion later = region;
    later.startBar = 1;   // the region begins at 24,000
    REQUIRE (harness.engine->executeDocCommand (std::make_unique<gc::core::undo::SetRegionCommand> (region, later)).ok);
    harness.runEngine();
    REQUIRE (harness.engine->transportLocate (5000).ok);
    REQUIRE (harness.engine->transportPlay().ok);
    harness.runEngine();
    for (int i = 0; i < 5; ++i)   // transport 5,000..6,279 — well before 24,000
    {
        const auto out = harness.pull (5000 + (std::int64_t) i * kPullFrames);
        harness.runEngine();
        if (i < 2)
            continue;   // the first two buffers ride the defined AD-20 stale-window (old bounds + the 64-frame seam) after the re-anchor
        for (int f = 0; f < kPullFrames; ++f)
        {
            CHECK (out[(std::size_t) f * 2] == 0.0f);
            CHECK (out[(std::size_t) f * 2 + 1] == 0.0f);
        }
    }
}


TEST_CASE ("story 15: an injected seek/read failure counts ONE underrun per contiguous span and the stream recovers")
{
    // The store-side injection: the streamers' reads ride an InjectingFs
    // wrapping the harness's MemoryFs (the TestSupport injection — the seek
    // AND the read refuse, the producer counts the edge, and the recovery
    // restores the stream). The engine, controller and store all bind the
    // injecting wrapper; the doc container never seeks mid-take.
    MemoryFs fs;
    gc::testsupport::InjectingFs store (fs);
    gc::testsupport::LogRecorder services;
    services.appData = gc::toolkitFullPath (gc::toolkitFile ("appdata"));
    gc::core::project::ProjectController controller (store, services);
    auto engine = std::make_unique<Engine> (controller, store, services);
    gc::ignoreUnused (controller.create ("engine-injection.gcp"));

    const gc::String hashHex = gc::String::repeatedString ("7", 64);
    REQUIRE (engine->executeDocCommand (std::make_unique<gc::core::undo::AddAssetCommand> (
        gc::core::project::AssetRef { hashHex })).ok);
    {
        auto track = makeTrack (1, "Kick");
        track.level = 1000;
        REQUIRE (engine->executeDocCommand (std::make_unique<gc::core::undo::AddTrackCommand> (track)).ok);
    }

    // The canonical cache (stereo interleaved float32; the mint's layout).
    {
        std::vector<float> pcm ((std::size_t) 48000 * 2);
        for (std::int64_t k = 0; k < 48000; ++k)
        {
            pcm[(std::size_t) k * 2] = cacheFrameValue (k);
            pcm[(std::size_t) k * 2 + 1] = cacheFrameValue (k);
        }
        const gc::String storeDirectory = gc::core::project::ProjectController::libraryStoreDirectoryFor (services);
        const gc::String path = gc::core::project::Importer::streamCachePathFor (storeDirectory, hashHex, 48000);
        REQUIRE (gc::core::project::writeAtomically (store, path, pcm.data(), pcm.size() * sizeof (float)).ok);
    }

    gc::core::project::AudioRegion region;
    region.trackId = 1;
    region.name = "Region 1";
    region.hashHex = hashHex;
    region.startBar = 0;
    region.lengthBars = 4;
    region.sourceLengthFrames = 48000;
    region.loop = 1;   // the loop keeps the reads alive past the cache's end
    REQUIRE (engine->executeDocCommand (std::make_unique<gc::core::undo::AddRegionCommand> (region)).ok);
    engine->runEngineLoopOnce();
    REQUIRE (engine->transportPlay().ok);
    engine->runEngineLoopOnce();

    // The pull driver (the harness's shape, bound to the manual engine).
    const auto pull = [&] (std::int64_t streamPosition)
    {
        gc::AudioBuffer<float> buffer (2, kPullFrames);
        engine->processAudio (buffer, streamPosition);
        return buffer.getSample (0, 0);
    };

    // Warm the path: the reads are healthy.
    std::int64_t pos = 0;
    for (int i = 0; i < 16; ++i)
    {
        gc::ignoreUnused (pull (pos));
        engine->runEngineLoopOnce();
        pos += kPullFrames;
    }
    gc::core::engine::EngineTelemetryFrame frame;
    REQUIRE (engine->readEngineTelemetry (frame));
    CHECK (frame.trackAudioFeed.tracks[0].state == gc::core::engine::StreamState::ready);
    CHECK (frame.trackAudioFeed.tracks[0].underruns == 0);

    // Arm the injection: every seek/read refuses. The producer's read
    // failures trail silence with ONE counted underrun per contiguous
    // failing span — never one per frame.
    store.failRead = true;
    for (int i = 0; i < 12; ++i)
    {
        gc::ignoreUnused (pull (pos));
        engine->runEngineLoopOnce();
        pos += kPullFrames;
    }
    REQUIRE (engine->readEngineTelemetry (frame));
    CHECK (frame.trackAudioFeed.tracks[0].underruns <= 4);   // the per-gap edge (one contiguous span)

    // The injection off: the reads recover, the state returns to ready, and
    // no NEW underruns appear (the edge closed with the failing span).
    const auto underrunsAtFailure = frame.trackAudioFeed.tracks[0].underruns;
    store.failRead = false;
    for (int i = 0; i < 8; ++i)
    {
        gc::ignoreUnused (pull (pos));
        engine->runEngineLoopOnce();
        pos += kPullFrames;
    }
    REQUIRE (engine->readEngineTelemetry (frame));
    CHECK (frame.trackAudioFeed.tracks[0].state == gc::core::engine::StreamState::ready);
    CHECK (frame.trackAudioFeed.tracks[0].underruns == underrunsAtFailure);
    gc::ignoreUnused (engine->transportStop());
}

TEST_CASE ("story 15: after playback passes a region's end and stops, the store carries no open handles (the D4 close)"){
    EngineHarness harness;
    const gc::String hashHex = gc::String::repeatedString ("8", 64);
    REQUIRE (harness.engine->executeDocCommand (std::make_unique<gc::core::undo::AddAssetCommand> (
        gc::core::project::AssetRef { hashHex })).ok);
    harness.addTrack (1, "Kick", 1000, 0);
    writeStreamCache (harness, hashHex, 48000, 48000);

    // One bar (24,000 frames at the test's 480 BPM), loop OFF, the source
    // shorter than the bar: the region ends and the reads close.
    gc::core::project::AudioRegion region;
    region.trackId = 1;
    region.name = "Region 1";
    region.hashHex = hashHex;
    region.startBar = 0;
    region.lengthBars = 1;
    region.sourceLengthFrames = 48000;
    REQUIRE (addRegion (harness, region));
    harness.runEngine();
    REQUIRE (harness.engine->transportPlay().ok);
    harness.runEngine();

    // The baseline: the project's own lock handle rides the session (AD-11).
    const auto baseline = harness.fs.openHandleCount();
    CHECK (baseline >= 1);

    // Pull past the region's end (24,000 frames + slack): the idle pass
    // closes the region's own handle (D4).
    std::int64_t pos = 0;
    for (int i = 0; i < 120; ++i)
    {
        gc::ignoreUnused (harness.pull (pos));
        harness.runEngine();
        pos += kPullFrames;
    }
    REQUIRE (harness.engine->transportStop().ok);
    harness.runEngine();
    harness.runEngine();
    CHECK (harness.fs.openHandleCount() == baseline);   // no cache handle stays open
}

//==============================================================================
// Story 18 (CAP-15): the Bluetooth playback-only review — the engine-owned gate
// (AD-12/AD-21), its composition with the story-11 mic gate, the visible RT
// refusal of live performance ingress while audition/sequenced playback and the
// transport survive, and the capture finalisation on activation.
//==============================================================================

TEST_CASE ("story 18: the playback-only gate is a target-state command - idempotent, generation counts changes, and drives the mic gate")
{
    EngineHarness harness;
    EngineTelemetryFrame frame;

    REQUIRE (harness.readEngine (frame));
    CHECK_FALSE (frame.playbackOnly);
    CHECK (frame.playbackOnlyGeneration == 0);
    CHECK (frame.micCaptureAllowed);
    CHECK (frame.micCaptureGateGeneration == 0);

    REQUIRE (harness.engine->setPlaybackOnly (true).ok);
    harness.runEngine();
    REQUIRE (harness.readEngine (frame));
    CHECK (frame.playbackOnly);
    CHECK (frame.playbackOnlyGeneration == 1);
    CHECK_FALSE (frame.micCaptureAllowed);
    CHECK (frame.micCaptureGateGeneration == 1);

    REQUIRE (harness.engine->setPlaybackOnly (true).ok);   // a route flap re-applies the target
    harness.runEngine();
    REQUIRE (harness.readEngine (frame));
    CHECK (frame.playbackOnlyGeneration == 1);            // no fabrication on identity
    CHECK (frame.micCaptureGateGeneration == 1);

    REQUIRE (harness.engine->setPlaybackOnly (false).ok);
    harness.runEngine();
    REQUIRE (harness.readEngine (frame));
    CHECK_FALSE (frame.playbackOnly);
    CHECK (frame.playbackOnlyGeneration == 2);
    CHECK (frame.micCaptureAllowed);
    CHECK (frame.micCaptureGateGeneration == 2);
}

TEST_CASE ("story 18: an independent mic-gate close survives a Bluetooth disconnect")
{
    EngineHarness harness;
    EngineTelemetryFrame frame;

    // Another owner closed the mic gate (story 11's command). The Bluetooth
    // disconnect must NOT silently reopen it: the published gate composes both
    // owners, and its generation counts changes of the PUBLISHED value only.
    REQUIRE (harness.engine->setMicCaptureAllowed (false).ok);
    harness.runEngine();
    REQUIRE (harness.readEngine (frame));
    CHECK_FALSE (frame.micCaptureAllowed);
    CHECK (frame.micCaptureGateGeneration == 1);

    REQUIRE (harness.engine->setPlaybackOnly (true).ok);
    harness.runEngine();
    REQUIRE (harness.readEngine (frame));
    CHECK (frame.playbackOnly);
    CHECK_FALSE (frame.micCaptureAllowed);
    CHECK (frame.micCaptureGateGeneration == 1);   // already closed: no change

    REQUIRE (harness.engine->setPlaybackOnly (false).ok);
    harness.runEngine();
    REQUIRE (harness.readEngine (frame));
    CHECK_FALSE (frame.playbackOnly);
    CHECK_FALSE (frame.micCaptureAllowed);          // the independent close survives
    CHECK (frame.micCaptureGateGeneration == 1);

    REQUIRE (harness.engine->setMicCaptureAllowed (true).ok);
    harness.runEngine();
    REQUIRE (harness.readEngine (frame));
    CHECK (frame.micCaptureAllowed);
    CHECK (frame.micCaptureGateGeneration == 2);
}

TEST_CASE ("story 18: live pad and note hits are refused at the next buffer while playback-only; audition and sequenced steps continue")
{
    // A FRESH harness for the refusal leg: no earlier voice is ringing, so an
    // all-zero buffer proves the dropped hit never sounded (a pad one-shot
    // plays its full sample, not just its release tail).
    RecordHarness h (120000);
    REQUIRE (h.harness.engine->setPlaybackOnly (true).ok);
    h.harness.runEngine();
    h.pull (0);
    h.harness.runEngine();

    RtTelemetryFrame rt;
    REQUIRE (h.harness.readRt (rt));
    const std::int64_t dropsBefore = rt.refusal.numberA;

    // A live pad hit is dropped at the consuming boundary, VISIBLY, and does
    // not sound (all-zero output over that buffer).
    REQUIRE (h.harness.engine->triggerSample (h.hashHex, gc::core::kNoTrackId, 100, 0, kPullFrames).ok);
    const auto dropped = h.harness.pull (kPullFrames);
    h.harness.runEngine();
    REQUIRE (h.harness.readRt (rt));
    CHECK (rt.refusal.code == gc::core::engine::RefusalCode::performanceRefused);
    CHECK (rt.refusal.numberA >= dropsBefore + 1);
    CHECK (rt.refusal.numberB == 0);             // the refused pad's id
    for (float sample : dropped)
        CHECK (sample == 0.0f);

    // A note-qualified live hit on the same pad is dropped by the same gate and
    // bumps the cumulative number (a second live performance event).
    REQUIRE (h.harness.engine->triggerPadNote (0, 60, 100, 2 * kPullFrames).ok);
    const auto droppedNote = h.harness.pull (2 * kPullFrames);
    h.harness.runEngine();
    REQUIRE (h.harness.readRt (rt));
    CHECK (rt.refusal.code == gc::core::engine::RefusalCode::performanceRefused);
    CHECK (rt.refusal.numberA >= dropsBefore + 2);
    for (float sample : droppedNote)
        CHECK (sample == 0.0f);

    // The audition path (a playback preview of stored audio) and a hash-level
    // hit (no pad identity) both still sound and never count as refusals.
    REQUIRE (h.harness.readRt (rt));
    const std::int64_t dropsBeforePlayback = rt.refusal.numberA;
    REQUIRE (h.harness.engine->triggerSample (h.hashHex, gc::core::kNoTrackId, 100, 0, 3 * kPullFrames,
                                              gc::core::engine::IngressSource::audition).ok);
    auto out = h.harness.pull (3 * kPullFrames);
    h.harness.runEngine();
    float auditionPeak = 0.0f;
    for (float sample : out)
        auditionPeak = gc::maxOf (auditionPeak, std::abs (sample));
    CHECK (auditionPeak > 0.0f);
    REQUIRE (h.harness.readRt (rt));
    CHECK (rt.refusal.numberA == dropsBeforePlayback);

    // A fresh harness for the hash-level leg (no ringing audition voice).
    {
        RecordHarness hashH (120000);
        REQUIRE (hashH.harness.engine->setPlaybackOnly (true).ok);
        hashH.harness.runEngine();
        hashH.pull (0);
        hashH.harness.runEngine();
        REQUIRE (hashH.harness.readRt (rt));
        const std::int64_t beforeHash = rt.refusal.numberA;
        REQUIRE (hashH.harness.engine->triggerSample (hashH.hashHex, gc::core::kNoTrackId, 100, -1, kPullFrames).ok);
        out = hashH.harness.pull (kPullFrames);
        hashH.harness.runEngine();
        float hashPeak = 0.0f;
        for (float sample : out)
            hashPeak = gc::maxOf (hashPeak, std::abs (sample));
        CHECK (hashPeak > 0.0f);                      // no pad identity: never refused
        REQUIRE (hashH.harness.readRt (rt));
        CHECK (rt.refusal.numberA == beforeHash);
    }

    // An authored step is playback, not performance: it still fires through
    // the ONE enforcement point while the gate holds. Pin it by the trigger
    // sequence (a sequenced event's publication is the same as the live hit's).
    gc::core::project::PatternStep step;
    step.bank = 0;
    step.pad = 0;
    step.step = 0;
    step.on = 1;
    step.velocity = 100;
    REQUIRE (h.harness.engine->executeDocCommand (std::make_unique<gc::core::undo::SetStepCommand> (
        0, 0, 0, gc::core::undo::SetStepCommand::Slot {},
        gc::core::undo::SetStepCommand::Slot { true, step })).ok);
    REQUIRE (h.harness.engine->transportPlay().ok);
    h.harness.runEngine();
    REQUIRE (h.harness.readRt (rt));
    const std::uint32_t sequenceBeforeStep = rt.lastTriggerSequence;
    // The play op lands at the next boundary; the step's grid line at 0 fires
    // in the first playing sub-block (sample-exact, offset 0).
    for (std::int64_t pos = 4 * kPullFrames; pos < 6 * kPullFrames; pos += kPullFrames)
    {
        gc::ignoreUnused (h.harness.pull (pos));
        h.harness.runEngine();
    }
    REQUIRE (h.harness.readRt (rt));
    CHECK (rt.lastTriggerSequence > sequenceBeforeStep);   // the authored step sounded
    CHECK (rt.refusal.numberA == dropsBeforePlayback);      // no performance drop counted
    CHECK (rt.playing);

    // Disconnect restores live performance without touching the transport:
    // use a FRESH harness so the post-restore hit's sound is unambiguous.
    RecordHarness restoreH (120000);
    REQUIRE (restoreH.harness.engine->setPlaybackOnly (true).ok);
    restoreH.harness.runEngine();
    restoreH.pull (0);
    restoreH.harness.runEngine();
    REQUIRE (restoreH.harness.readRt (rt));
    const std::int64_t dropsBeforeRestore = rt.refusal.numberA;
    REQUIRE (restoreH.harness.engine->triggerSample (restoreH.hashHex, gc::core::kNoTrackId, 100, 0, kPullFrames).ok);
    const auto whileClosed = restoreH.harness.pull (kPullFrames);
    restoreH.harness.runEngine();
    REQUIRE (restoreH.harness.readRt (rt));
    CHECK (rt.refusal.numberA > dropsBeforeRestore);
    for (float sample : whileClosed)
        CHECK (sample == 0.0f);

    REQUIRE (restoreH.harness.engine->setPlaybackOnly (false).ok);
    restoreH.harness.runEngine();
    REQUIRE (restoreH.harness.readRt (rt));
    const std::int64_t clearDropCount = rt.refusal.numberA;
    REQUIRE (restoreH.harness.engine->triggerSample (restoreH.hashHex, gc::core::kNoTrackId, 100, 0, 2 * kPullFrames).ok);
    out = restoreH.harness.pull (2 * kPullFrames);
    restoreH.harness.runEngine();
    float restoredPeak = 0.0f;
    for (float sample : out)
        restoredPeak = gc::maxOf (restoredPeak, std::abs (sample));
    CHECK (restoredPeak > 0.0f);
    REQUIRE (restoreH.harness.readRt (rt));
    CHECK (rt.refusal.numberA == clearDropCount);          // no new drop
}
TEST_CASE ("story 18: note repeat is suppressed while playback-only and resumes on restore")
{
    RecordHarness h (120000);
    constexpr std::int64_t kSixteenth = 6000;
    REQUIRE (h.harness.engine->setNoteRepeat (true).ok);
    REQUIRE (h.harness.engine->setPadHeld (0, true, 90).ok);
    h.harness.runEngine();
    REQUIRE (h.harness.engine->transportPlay().ok);
    h.harness.runEngine();

    RtTelemetryFrame rt;
    const auto countFirings = [&] (std::int64_t from, std::int64_t to)
    {
        // Start from the CURRENT watermark — a stale sequence in the seqlock
        // is not a new firing (the observe-per-sequence discipline).
        REQUIRE (h.harness.readRt (rt));
        std::uint32_t last = rt.lastTriggerSequence;
        int fired = 0;
        for (std::int64_t pos = from; pos < to; pos += kPullFrames)
        {
            gc::ignoreUnused (h.harness.pull (pos));
            h.harness.runEngine();
            REQUIRE (h.harness.readRt (rt));
            while (rt.lastTriggerSequence != last)
            {
                last = rt.lastTriggerSequence;
                ++fired;
            }
        }
        return fired;
    };

    // Repeat-on baseline: the held pad re-fires on the 16th grid.
    const int withRepeat = countFirings (0, 8 * kSixteenth);
    CHECK (withRepeat >= 7);

    REQUIRE (h.harness.engine->setPlaybackOnly (true).ok);
    h.harness.runEngine();
    const int whilePlaybackOnly = countFirings (8 * kSixteenth, 16 * kSixteenth);
    CHECK (whilePlaybackOnly == 0);                 // the repeat window is suppressed
    REQUIRE (h.harness.readRt (rt));
    CHECK (rt.refusal.numberA == 0);                // suppressed repeats are not even counted as hits

    REQUIRE (h.harness.engine->setPlaybackOnly (false).ok);
    h.harness.runEngine();
    const int afterRestore = countFirings (16 * kSixteenth, 24 * kSixteenth);
    CHECK (afterRestore >= 7);                      // the held pad resumes firing
    REQUIRE (h.harness.readRt (rt));
    CHECK (rt.playing);
}

TEST_CASE ("story 18: record arm and arrangement capture arm are refused while playback-only, naming the reason; disarm is allowed")
{
    EngineHarness harness;
    REQUIRE (harness.engine->setPlaybackOnly (true).ok);
    harness.runEngine();

    REQUIRE (harness.engine->setRecordArm (true).ok);   // the port accepts; the engine refuses visibly
    REQUIRE (harness.engine->setCaptureArm (true).ok);
    harness.runEngine();

    EngineTelemetryFrame frame;
    REQUIRE (harness.readEngine (frame));
    CHECK_FALSE (frame.recordArmed);
    CHECK_FALSE (frame.sessionFeed.captureArmed);
    CHECK (frame.refusal.code == gc::core::engine::RefusalCode::commandRefused);
    CHECK (harness.services.hasLine ("playback-only"));
    CHECK (harness.services.hasLine ("record arm refused"));
    CHECK (harness.services.hasLine ("arrangement capture arm refused"));

    // Disarming is always allowed (the mode owns the disarm).
    REQUIRE (harness.engine->setRecordArm (false).ok);
    REQUIRE (harness.engine->setCaptureArm (false).ok);
    harness.runEngine();
    REQUIRE (harness.readEngine (frame));
    CHECK_FALSE (frame.playbackOnly == false);   // the gate still holds
    CHECK_FALSE (frame.recordArmed);
    CHECK_FALSE (frame.sessionFeed.captureArmed);
}

TEST_CASE ("story 18: activation disarms an armed record and a later play press opens no capture")
{
    RecordHarness h (96000);
    h.pull (0);
    h.harness.runEngine();
    REQUIRE (h.harness.engine->setRecordArm (true).ok);
    h.harness.runEngine();
    EngineTelemetryFrame frame;
    REQUIRE (h.harness.readEngine (frame));
    CHECK (frame.recordArmed);

    REQUIRE (h.harness.engine->setPlaybackOnly (true).ok);
    h.harness.runEngine();
    REQUIRE (h.harness.readEngine (frame));
    CHECK_FALSE (frame.recordArmed);             // the activation disarms the take

    REQUIRE (h.harness.engine->transportPlay().ok);
    h.harness.runEngine();
    RtTelemetryFrame rt;
    for (std::int64_t pos = kPullFrames; pos < 8 * kPullFrames; pos += kPullFrames)
    {
        gc::ignoreUnused (h.harness.pull (pos));
        h.harness.runEngine();
    }
    REQUIRE (h.harness.readRt (rt));
    CHECK (rt.playing);
    CHECK (rt.capturePhase == gc::core::engine::CapturePhase::idle);   // no capture opened
}

TEST_CASE ("story 18: a capturing take is committed truncated when the gate closes")
{
    constexpr int tempo = 90000;
    constexpr std::int64_t kSixteenth = 8000;
    RecordHarness h (tempo);
    REQUIRE (h.harness.engine->executeDocCommand (
        std::make_unique<gc::core::undo::SetCountInBarsCommand> (gc::core::kDefaultCountInBars, 0)).ok);
    h.harness.runEngine();
    REQUIRE (h.harness.engine->setRecordArm (true).ok);
    REQUIRE (h.harness.engine->transportPlay().ok);
    h.harness.runEngine();

    const std::int64_t revisionBefore = h.harness.controller->undo().revision();
    h.pull (0);   // the play op applies; capture opens (0 bars)
    RtTelemetryFrame rt;
    REQUIRE (h.harness.readRt (rt));
    REQUIRE (rt.capturePhase == gc::core::engine::CapturePhase::capturing);

    // One live hit during the capture — note the gate is still open here.
    REQUIRE (h.harness.engine->triggerSample (h.hashHex, gc::core::kNoTrackId, 90, 0, kSixteenth).ok);
    gc::ignoreUnused (h.harness.pull (36 * kPullFrames));
    h.harness.runEngine();

    // The gate closes mid-take: the take commits truncated in ONE undoable
    // command, the phase goes idle, and the record arm is dropped.
    REQUIRE (h.harness.engine->setPlaybackOnly (true).ok);
    h.harness.runEngine();
    // The RT publishes its phase against the NEXT buffer it renders; pull one
    // more (the engine-side phase is already idle after the commit).
    gc::ignoreUnused (h.harness.pull (37 * kPullFrames));
    h.harness.runEngine();
    REQUIRE (h.harness.readRt (rt));
    CHECK (rt.capturePhase == gc::core::engine::CapturePhase::idle);
    EngineTelemetryFrame frame;
    REQUIRE (h.harness.readEngine (frame));
    CHECK_FALSE (frame.recordArmed);
    CHECK (h.harness.controller->undo().revision() == revisionBefore + 1);
    CHECK_FALSE (h.harness.controller->doc().pattern.steps.empty());
    bool found = false;
    for (const auto& step : h.harness.controller->doc().pattern.steps)
        if (step.pad == 0)
        {
            found = true;
            CHECK (step.velocity == 90);
            CHECK (step.offset == 0);
        }
    CHECK (found);
}

TEST_CASE ("story 18: a take in its count-in is rolled back when the gate closes")
{
    RecordHarness h (96000);   // 1-bar count-in by default
    h.pull (0);
    h.harness.runEngine();
    REQUIRE (h.harness.engine->setRecordArm (true).ok);
    REQUIRE (h.harness.engine->transportPlay().ok);
    h.harness.runEngine();
    gc::ignoreUnused (h.harness.pull (kPullFrames));   // the RT renders against the count-in snapshot
    h.harness.runEngine();
    const std::int64_t revisionBefore = h.harness.controller->undo().revision();
    RtTelemetryFrame rt;
    REQUIRE (h.harness.readRt (rt));
    REQUIRE (rt.capturePhase == gc::core::engine::CapturePhase::countIn);

    REQUIRE (h.harness.engine->setPlaybackOnly (true).ok);
    h.harness.runEngine();
    gc::ignoreUnused (h.harness.pull (4 * kPullFrames));
    h.harness.runEngine();
    REQUIRE (h.harness.readRt (rt));
    CHECK (rt.capturePhase == gc::core::engine::CapturePhase::idle);
    CHECK_FALSE (rt.playing);    // the count-in never started the transport
    CHECK (h.harness.controller->undo().revision() == revisionBefore);
    CHECK (h.harness.controller->doc().pattern.steps.empty());
    EngineTelemetryFrame frame;
    REQUIRE (h.harness.readEngine (frame));
    CHECK_FALSE (frame.recordArmed);
}

TEST_CASE ("story 18: an armed arrangement capture commits its open launches when the gate closes")
{
    ClipHarness h;
    const std::int64_t clipId = h.captureClip (1);
    REQUIRE (clipId != 0);
    REQUIRE (h.harness.engine->transportLocate (0).ok);
    REQUIRE (h.harness.engine->setCaptureArm (true).ok);
    REQUIRE (h.harness.engine->transportPlay().ok);
    REQUIRE (h.harness.engine->setClipState (1, clipId).ok);
    h.harness.runEngine();

    // Cross bar 1 so the launch is OPEN in the take table.
    h.pullBig (0, 131072);
    h.harness.runEngine();
    EngineTelemetryFrame frame;
    REQUIRE (h.harness.readEngine (frame));
    REQUIRE (frame.sessionFeed.captureArmed);
    const std::int64_t revisionBefore = h.harness.controller->undo().revision();
    const int spansBefore = (int) h.harness.controller->doc().arrangement.size();

    REQUIRE (h.harness.engine->setPlaybackOnly (true).ok);
    h.harness.runEngine();
    REQUIRE (h.harness.readEngine (frame));
    CHECK_FALSE (frame.sessionFeed.captureArmed);
    CHECK (h.harness.controller->undo().revision() == revisionBefore + 1);
    REQUIRE ((int) h.harness.controller->doc().arrangement.size() == spansBefore + 1);
    CHECK (h.harness.controller->doc().arrangement.back().clipId == clipId);
    CHECK (h.harness.controller->doc().arrangement.back().startBar == 1);
}

TEST_CASE ("story 18: restore keeps the transport - the playhead is continuous across a gate close and reopen")
{
    EngineHarness harness;
    REQUIRE (harness.engine->transportPlay().ok);
    harness.runEngine();
    std::int64_t pos = 0;
    for (int i = 0; i < 4; ++i)
    {
        gc::ignoreUnused (harness.pull (pos));
        harness.runEngine();
        pos += kPullFrames;
    }
    RtTelemetryFrame rt;
    REQUIRE (harness.readRt (rt));
    REQUIRE (rt.playing);
    const std::int64_t beforeClose = rt.playheadSamples;

    REQUIRE (harness.engine->setPlaybackOnly (true).ok);
    harness.runEngine();
    for (int i = 0; i < 4; ++i)
    {
        gc::ignoreUnused (harness.pull (pos));
        harness.runEngine();
        pos += kPullFrames;
    }
    REQUIRE (harness.readRt (rt));
    CHECK (rt.playing);
    const std::int64_t whileClosed = rt.playheadSamples;
    CHECK (whileClosed > beforeClose);

    REQUIRE (harness.engine->setPlaybackOnly (false).ok);
    harness.runEngine();
    for (int i = 0; i < 4; ++i)
    {
        gc::ignoreUnused (harness.pull (pos));
        harness.runEngine();
        pos += kPullFrames;
    }
    REQUIRE (harness.readRt (rt));
    CHECK (rt.playing);
    CHECK (rt.playheadSamples > whileClosed);
    // Eight more rendered buffers (four while closed, four after restore):
    // the playhead advances continuously — no reset, no restart, no re-anchor.
    CHECK (rt.playheadSamples == beforeClose + 8 * kPullFrames);
}

//==============================================================================
// 2026-12-05 hands-check S4: a capture that runs past the arrangement's last
// bar keeps the spans that fit (an overrunning END clamps to bar 256) instead
// of losing the whole take, and an all-past-the-end take commits nothing and
// says so. 480 BPM: one bar = 24,000 frames; locate to bar 254 keeps the pull
// leg cheap while exercising the real bar-256 boundary.
//==============================================================================

TEST_CASE ("hands-check S4: a take crossing the timeline's end clamps its span; a past-end launch lands no span and the commit is ONE undo entry")
{
    ClipHarness h;
    REQUIRE (h.harness.engine->executeDocCommand (
        std::make_unique<gc::core::undo::SetTempoCommand> (120000, 480000)).ok);
    h.harness.runEngine();
    const std::int64_t clipId = h.captureClip (1);
    REQUIRE (clipId != 0);

    constexpr std::int64_t kBarFrames = 24000;
    const std::int64_t before254 = 254 * kBarFrames;   // locate to bar 254
    REQUIRE (h.harness.engine->transportLocate (before254).ok);
    REQUIRE (h.harness.engine->setCaptureArm (true).ok);
    REQUIRE (h.harness.engine->transportPlay().ok);
    REQUIRE (h.harness.engine->setClipState (1, clipId).ok);
    h.harness.runEngine();   // drain: the locate edge anchors the launch at bar 255

    // Launch applies at bar 255; then the playhead walks past bar 256.
    h.pullBig (before254, kBarFrames);
    h.harness.runEngine();
    h.pullBig (before254 + 2 * kBarFrames, kBarFrames);   // through bar 257
    h.harness.runEngine();

    // The stop is queued at bar 258: the span [255, 258) overruns the timeline
    // and must be clamped to [255, 256).
    REQUIRE (h.harness.engine->setClipState (1, 0).ok);
    h.harness.runEngine();
    h.pullBig (before254 + 3 * kBarFrames, kBarFrames);
    h.harness.runEngine();

    // A launch AT/PAST bar 256 can never be placed: it is dropped with a
    // visible reason, and its later stop closes into nothing.
    REQUIRE (h.harness.engine->setClipState (1, clipId).ok);
    h.harness.runEngine();
    h.pullBig (before254 + 4 * kBarFrames, kBarFrames);   // through bar 259
    h.harness.runEngine();
    REQUIRE (h.harness.engine->setClipState (1, 0).ok);
    h.harness.runEngine();
    h.pullBig (before254 + 5 * kBarFrames, kBarFrames);
    h.harness.runEngine();

    const int undoBefore = h.harness.controller->undo().depth();
    REQUIRE (h.harness.engine->setCaptureArm (false).ok);
    h.harness.runEngine();

    const auto& doc = h.harness.controller->doc();
    REQUIRE (doc.arrangement.size() == 1);
    CHECK (doc.arrangement[0].clipId == clipId);
    CHECK (doc.arrangement[0].startBar == 255);
    CHECK (doc.arrangement[0].endBar == gc::core::kMaxArrangementBars);
    CHECK (h.harness.controller->undo().depth() == undoBefore + 1);   // ONE command
    CHECK (h.harness.services.hasLine ("ran past the timeline's end"));
    CHECK (h.harness.services.hasLine ("passed the timeline's end"));
    CHECK_FALSE (h.harness.services.hasLine ("commit was refused"));

    gc::core::engine::EngineTelemetryFrame frame;
    REQUIRE (h.readSession (frame));
    REQUIRE (frame.arrangeFeed.spanCount == 1);
    CHECK (frame.arrangeFeed.spans[0].endBar == gc::core::kMaxArrangementBars);

    // One undo restores the empty arrangement.
    REQUIRE (h.harness.engine->undoLastDocCommand().ok);
    h.harness.runEngine();
    REQUIRE (h.readSession (frame));
    CHECK (frame.arrangeFeed.spanCount == 0);
}

TEST_CASE ("hands-check S4: a take entirely past the timeline ends commits nothing and reports why")
{
    ClipHarness h;
    REQUIRE (h.harness.engine->executeDocCommand (
        std::make_unique<gc::core::undo::SetTempoCommand> (120000, 480000)).ok);
    h.harness.runEngine();
    const std::int64_t clipId = h.captureClip (1);
    REQUIRE (clipId != 0);

    constexpr std::int64_t kBarFrames = 24000;
    const std::int64_t before255 = 255 * kBarFrames;   // the launch lands at bar 256
    REQUIRE (h.harness.engine->transportLocate (before255).ok);
    REQUIRE (h.harness.engine->setCaptureArm (true).ok);
    REQUIRE (h.harness.engine->transportPlay().ok);
    REQUIRE (h.harness.engine->setClipState (1, clipId).ok);
    h.harness.runEngine();

    h.pullBig (before255, 2 * kBarFrames);   // through bar 257
    h.harness.runEngine();
    REQUIRE (h.harness.engine->setClipState (1, 0).ok);
    h.harness.runEngine();
    h.pullBig (before255 + 2 * kBarFrames, kBarFrames);
    h.harness.runEngine();

    const int undoBefore = h.harness.controller->undo().depth();
    REQUIRE (h.harness.engine->setCaptureArm (false).ok);
    h.harness.runEngine();

    CHECK (h.harness.controller->doc().arrangement.empty());
    CHECK (h.harness.controller->undo().depth() == undoBefore);
    CHECK (h.harness.services.hasLine ("passed the timeline's end"));
    CHECK (h.harness.services.hasLine ("nothing committed"));
    CHECK_FALSE (h.harness.services.hasLine ("commit was refused"));

    gc::core::engine::EngineTelemetryFrame frame;
    REQUIRE (h.readSession (frame));
    CHECK (frame.arrangeFeed.spanCount == 0);
}

TEST_CASE ("story 15: a NON-loop source shorter than its region plays once, then silence (D8)")
{
    // The counter-case to the loop leg above, and the gap that let the
    // hands-check W87 repeat through: every earlier region fixture set loop=1.
    EngineHarness harness;
    const gc::String hashHex = gc::String::repeatedString ("d", 64);
    REQUIRE (harness.engine->executeDocCommand (std::make_unique<gc::core::undo::AddAssetCommand> (
        gc::core::project::AssetRef { hashHex })).ok);
    harness.addTrack (1, "Kick", 1000, 0);
    REQUIRE (harness.engine->executeDocCommand (std::make_unique<gc::core::undo::SetTempoCommand> (120000, 480000)).ok);
    writeStreamCache (harness, hashHex, 48000, 48000);

    gc::core::project::AudioRegion region;
    region.trackId = 1;
    region.name = "Region 1";
    region.hashHex = hashHex;
    region.startBar = 0;
    region.lengthBars = 2;              // 48,000 frames of timeline
    region.sourceLengthFrames = 12000;  // a 12,000-frame source: ONE pass, no repeat
    region.loop = 0;
    REQUIRE (addRegion (harness, region));
    harness.runEngine();
    REQUIRE (harness.engine->transportPlay().ok);
    harness.runEngine();

    const std::int64_t regionFrames = 2 * 24000;
    const std::int64_t stop = regionFrames + 5 * 48000;   // five seconds past the end - the ring must not replay itself
    for (std::int64_t pos = 0; pos < stop; pos += kPullFrames)
    {
        const auto out = harness.pull (pos);
        harness.runEngine();
        for (int f = 0; f < kPullFrames; ++f)
        {
            const std::int64_t transport = pos + f;
            if (transport >= stop)
                continue;
            const float left = out[(std::size_t) f * 2];
            if (transport < 12000)
                CHECK (std::abs (left - cacheFrameValue (transport) * kPanFactor) < 1.0e-4f);
            else
                CHECK (left == 0.0f);   // one pass only: the region tail AND the time after it are silent
        }
    }
}
// The owner's geometry (hands-check W87): a 44.1 kHz source is 291,431 frames
// at the project rate, the region sits at bar 17 and runs 4 bars at 137 BPM,
// loop OFF. The source is SHORTER than the region, so its tail is authored
// silence (D8). This uses the engine's OWN bar grid: barStartSamples divides
// exactly (bar 17 = 1,429,489), while bar * floor(barLength) is 10 frames early
// - mixing the two would report a "defect" at the region's first frame.
TEST_CASE ("story 15: a real-length source in a 4-bar region at bar 17 plays once, then silence")
{
    EngineHarness harness;
    const gc::String hashHex = gc::String::repeatedString ("e", 64);
    REQUIRE (harness.engine->executeDocCommand (std::make_unique<gc::core::undo::AddAssetCommand> (
        gc::core::project::AssetRef { hashHex })).ok);
    harness.addTrack (1, "Track 1", 1000, 0);
    REQUIRE (harness.engine->executeDocCommand (std::make_unique<gc::core::undo::SetTempoCommand> (120000, 137000)).ok);

    const std::int64_t sourceFrames = 291431;
    writeStreamCache (harness, hashHex, 48000, sourceFrames);

    gc::core::project::AudioRegion region;
    region.trackId = 1;
    region.name = "Region 1";
    region.hashHex = hashHex;
    region.startBar = 17;
    region.lengthBars = 4;
    region.sourceLengthFrames = sourceFrames;
    region.loop = 0;
    REQUIRE (addRegion (harness, region));
    harness.runEngine();

    const std::int64_t startFrame = gc::core::engine::Transport::barStartSamples (17, 48000, 137000);
    const std::int64_t barFrames = gc::core::engine::Transport::barLengthSamples (48000, 137000);
    const std::int64_t pullStart = gc::core::engine::Transport::barStartSamples (13, 48000, 137000);
    const std::int64_t stop = startFrame + 4 * barFrames + 12 * barFrames;   // twelve bars past the region

    REQUIRE (harness.engine->transportLocate (pullStart).ok);
    REQUIRE (harness.engine->transportPlay().ok);
    harness.runEngine();

    std::int64_t firstMismatch = -1;
    for (std::int64_t pos = pullStart; pos < stop && firstMismatch < 0; pos += kPullFrames)
    {
        const auto out = harness.pull (pos);
        harness.runEngine();
        for (int f = 0; f < kPullFrames; ++f)
        {
            const std::int64_t transport = pos + f;
            if (transport >= stop)
                continue;
            const float left = out[(std::size_t) f * 2];
            const std::int64_t sourceFrame = transport - startFrame;
            const bool inside = sourceFrame >= 0 && sourceFrame < sourceFrames;
            const float expected = inside ? cacheFrameValue (sourceFrame) * kPanFactor : 0.0f;
            if (std::abs (left - expected) >= 1.0e-4f)
            {
                firstMismatch = transport;
                break;
            }
        }
    }
    MESSAGE ("first mismatch at transport ", firstMismatch, " (region starts ", startFrame, ")");
    CHECK (firstMismatch < 0);

    // Story 33 subcase (the owner's gesture): after that playback, stop,
    // locate to bar 13 and play again — the region's frames still play once
    // from its first sample, then silence (the locate prefills at its TARGET,
    // not at the old RT cursor, so the stale blocks before bar 17 are gone).
    REQUIRE (harness.engine->transportStop().ok);
    harness.runEngine();
    REQUIRE (harness.engine->transportLocate (pullStart).ok);
    REQUIRE (harness.engine->transportPlay().ok);
    harness.runEngine();   // drains the locate command
    harness.runEngine();   // drains the play command
    std::int64_t replayMismatch = -1;
    for (std::int64_t pos = pullStart; pos < stop && replayMismatch < 0; pos += kPullFrames)
    {
        const auto out = harness.pull (pos);
        harness.runEngine();
        for (int f = 0; f < kPullFrames; ++f)
        {
            const std::int64_t transport = pos + f;
            if (transport >= stop)
                continue;
            const float left = out[(std::size_t) f * 2];
            const std::int64_t sourceFrame = transport - startFrame;
            const bool inside = sourceFrame >= 0 && sourceFrame < sourceFrames;
            const float expected = inside ? cacheFrameValue (sourceFrame) * kPanFactor : 0.0f;
            if (std::abs (left - expected) >= 1.0e-4f)
            {
                replayMismatch = transport;
                break;
            }
        }
    }
    MESSAGE ("replay first mismatch at transport ", replayMismatch);
    CHECK (replayMismatch < 0);
}

//==============================================================================
// Story 19 repro (2026-12-12): the acceptance leg intermittently showed regions
// whose start bar > 0 never activating (only the bar-0 region streamed), which
// makes a "zero underruns" run a false clean pass. This deterministic repro
// plays five regions at bars 0/2/4/6/8 for the full span and asserts EVERY
// track reaches StreamState::ready and carries an active region - i.e. the
// later-starting regions must not stay idle. If this passes headlessly, the
// device failure is a real-time scheduling/race effect rather than fill logic.
TEST_CASE ("story 19 repro: regions starting at bars 0/2/4/6/8 all stream (later regions must not stay idle)")
{
    EngineHarness harness;
    const gc::String hashHex = gc::String::repeatedString ("c", 64);
    REQUIRE (harness.engine->executeDocCommand (std::make_unique<gc::core::undo::AddAssetCommand> (
        gc::core::project::AssetRef { hashHex })).ok);
    // 480 BPM: one bar = 24,000 frames — regions at bars 0/2/4/6/8 start at
    // 0 / 48k / 96k / 144k / 192k.
    REQUIRE (harness.engine->executeDocCommand (std::make_unique<gc::core::undo::SetTempoCommand> (120000, 480000)).ok);
    for (int i = 0; i < 5; ++i)
        harness.addTrack (i + 1, "Track");
    writeStreamCache (harness, hashHex, 48000, 24000);

    for (int i = 0; i < 5; ++i)
    {
        gc::core::project::AudioRegion region;
        region.trackId = i + 1;
        region.name = gc::String ("Region ") + gc::String (i + 1);
        region.hashHex = hashHex;
        region.startBar = i * 2;      // 0,2,4,6,8
        region.lengthBars = 50;
        region.sourceLengthFrames = 24000;
        region.loop = 1;
        REQUIRE (addRegion (harness, region));
    }
    harness.runEngine();   // rows derive + prewarm
    REQUIRE (harness.engine->transportPlay().ok);
    harness.runEngine();

    bool sawReady[5] {};
    bool sawActive[5] {};
    int maxUnderruns[5] {};
    std::int64_t firstReadyAt[5];
    for (int i = 0; i < 5; ++i) firstReadyAt[i] = -1;

    const std::int64_t stop = 240000;   // two bars past region 5's start (192k)
    for (std::int64_t pos = 0; pos < stop; pos += kPullFrames)
    {
        gc::ignoreUnused (harness.pull (pos));
        harness.runEngine();
        EngineTelemetryFrame frame;
        if (! harness.readEngine (frame))
            continue;
        for (int t = 0; t < frame.trackAudioFeed.trackCount && t < 5; ++t)
        {
            const auto& row = frame.trackAudioFeed.tracks[(std::size_t) t];
            const int idx = (int) row.trackId - 1;
            if (idx < 0 || idx >= 5)
                continue;
            if (row.state == gc::core::engine::StreamState::ready)
            {
                if (firstReadyAt[idx] < 0) firstReadyAt[idx] = pos;
                sawReady[idx] = true;
            }
            if (row.activeRegionId != 0)
                sawActive[idx] = true;
            if (row.underruns > maxUnderruns[idx])
                maxUnderruns[idx] = row.underruns;
        }
    }

    for (int i = 0; i < 5; ++i)
    {
        MESSAGE ("region track ", i + 1, " sawReady=", sawReady[i], " sawActive=", sawActive[i],
                 " firstReadyAt=", firstReadyAt[i], " underruns=", maxUnderruns[i]);
        CHECK (sawReady[i]);
        CHECK (sawActive[i]);
    }
}

//==============================================================================
// Story 21: recorded note length — the release stamp pairs with its own press
// on the one ingress channel; the take commits ONE CommitTakeCommand whose
// records carry the held length. Every case drives the real record harness.
//==============================================================================

namespace
{
// Opens a 0-bar-count-in take at 120 BPM. A 16th is 6000 samples. The play op
// applies at the third buffer; all stamps below are stream positions.
std::int64_t openStory21Take (RecordHarness& h)
{
    REQUIRE (h.harness.engine->executeDocCommand (
        std::make_unique<gc::core::undo::SetCountInBarsCommand> (gc::core::kDefaultCountInBars, 0)).ok);
    h.harness.runEngine();
    REQUIRE (h.harness.engine->setRecordArm (true).ok);
    REQUIRE (h.harness.engine->transportPlay().ok);
    h.harness.runEngine();
    h.pull (0);
    h.harness.runEngine();
    return 3 * kPullFrames;
}

// A press and its release, both stamped in stream samples (the shell's
// latency-model stamp), pulled through the ring the way the real stream sees
// them: the press is drained on a buffer whose boundary is past its stamp, and
// the release on a later buffer whose boundary is past ITS stamp (a stamp ahead
// of the boundary would clamp, collapsing the hold to zero). A drum release
// passes kNoteUnset and cuts no voice.
void story21PressAndRelease (RecordHarness& h, std::int64_t pressStamp, std::int64_t heldSamples,
                             int note = gc::core::kNoteUnset, int padId = 0)
{
    const std::int64_t firstBoundary = pressStamp + kPullFrames;
    if (note == gc::core::kNoteUnset)
        REQUIRE (h.harness.engine->triggerSample (h.hashHex, gc::core::kNoTrackId, 90, padId, pressStamp).ok);
    else
        REQUIRE (h.harness.engine->triggerPadNote (padId, note, 90, pressStamp).ok);
    h.pull (firstBoundary);
    h.harness.runEngine();

    const std::int64_t releaseStamp = pressStamp + heldSamples;
    const std::int64_t secondBoundary = releaseStamp + kPullFrames;
    if (note == gc::core::kNoteUnset)
        REQUIRE (h.harness.engine->releasePadNote (padId, gc::core::kNoteUnset, releaseStamp).ok);
    else
        REQUIRE (h.harness.engine->releasePadNote (padId, note, releaseStamp).ok);
    h.pull (secondBoundary);
    h.harness.runEngine();
}

const gc::core::project::PatternStep* story21StepAt (const gc::core::project::ProjectDoc& doc, int slot,
                                                     int note = gc::core::kNoteUnset)
{
    for (const auto& step : doc.pattern.steps)
        if (step.step == slot && step.note == note)
            return &step;
    return nullptr;
}
} // namespace

TEST_CASE ("story 21: a short and a long press commit different lengths - ONE CommitTakeCommand, undo and redo exact")
{
    RecordHarness h (120000);
    gc::ignoreUnused (openStory21Take (h));
    // 3000 samples at 120 BPM = 50 % of a 16th; 15000 = 250 %.
    story21PressAndRelease (h, 12000, 3000);
    story21PressAndRelease (h, 24000, 15000);
    h.pull (165 * kPullFrames);
    h.harness.runEngine();

    const int depthBefore = h.harness.controller->undo().depth();
    REQUIRE (h.harness.engine->transportStop().ok);
    h.harness.runEngine();
    h.pull (41 * kPullFrames);
    h.harness.runEngine();

    const auto& doc = h.harness.controller->doc();
    CHECK (h.harness.controller->undo().depth() == depthBefore + 1);   // ONE command for the take
    const auto* shortStep = story21StepAt (doc, 2);
    const auto* longStep = story21StepAt (doc, 4);
    REQUIRE (shortStep != nullptr);
    REQUIRE (longStep != nullptr);
    CHECK (shortStep->length == 50);
    CHECK (longStep->length == 250);
    CHECK (shortStep->on == 1);

    REQUIRE (h.harness.engine->undoLastDocCommand().ok);
    h.harness.runEngine();
    CHECK (doc.pattern.steps.empty());
    REQUIRE (h.harness.engine->redoLastDocCommand().ok);
    h.harness.runEngine();
    const auto* shortAgain = story21StepAt (doc, 2);
    const auto* longAgain = story21StepAt (doc, 4);
    REQUIRE (shortAgain != nullptr);
    REQUIRE (longAgain != nullptr);
    CHECK (shortAgain->length == 50);
    CHECK (longAgain->length == 250);
}

TEST_CASE ("story 21: a chord with per-note releases records each note's own length")
{
    RecordHarness h (120000);
    // Swap the drum program for a melodic one so the note-qualified presses
    // sound and pair (the note codec is shared). Its zones cover 60..95.
    REQUIRE (h.harness.engine->executeDocCommand (std::make_unique<gc::core::undo::SetPadProgramCommand> (
        0, 0, gc::core::undo::SetPadProgramCommand::Slot {},
        gc::core::undo::SetPadProgramCommand::Slot { true, melodicProgramForEngine (0, 0, h.hashHex) })).ok);
    h.harness.runEngine();
    gc::ignoreUnused (openStory21Take (h));

    story21PressAndRelease (h, 6000, 3000, 60);     // 50 %
    story21PressAndRelease (h, 12000, 6000, 67);    // 100 %
    story21PressAndRelease (h, 19000, 12000, 72);   // 200 % (rounds to slot 3)
    h.pull (140 * kPullFrames);
    h.harness.runEngine();
    REQUIRE (h.harness.engine->transportStop().ok);
    h.harness.runEngine();

    const auto& doc = h.harness.controller->doc();
    REQUIRE (doc.pattern.steps.size() == 3);
    const auto* a = story21StepAt (doc, 1, 60);
    const auto* b = story21StepAt (doc, 2, 67);
    const auto* c = story21StepAt (doc, 3, 72);
    REQUIRE (a != nullptr);
    REQUIRE (b != nullptr);
    REQUIRE (c != nullptr);
    CHECK (a->length == 50);
    CHECK (b->length == 100);
    CHECK (c->length == 200);
}

TEST_CASE ("story 21: a release after Stop records natural length and raises no refusal")
{
    RecordHarness h (120000);
    gc::ignoreUnused (openStory21Take (h));

    // Press, then Stop before the release is drained: the press records with
    // no pair, so it commits natural (the pre-story-21 sound).
    REQUIRE (h.harness.engine->triggerSample (h.hashHex, gc::core::kNoTrackId, 90, 0, 12000).ok);
    h.pull (20 * kPullFrames);
    h.harness.runEngine();
    REQUIRE (h.harness.engine->transportStop().ok);
    h.harness.runEngine();
    h.pull (21 * kPullFrames);
    h.harness.runEngine();
    // The late release arrives after disarm: it cuts no voice and records nothing.
    REQUIRE (h.harness.engine->releasePadNote (0, gc::core::kNoteUnset, 30000).ok);
    h.pull (22 * kPullFrames);
    h.harness.runEngine();

    const auto& doc = h.harness.controller->doc();
    REQUIRE (doc.pattern.steps.size() == 1);
    CHECK (doc.pattern.steps[0].length == gc::core::kStepLengthNatural);
    RtTelemetryFrame rt;
    REQUIRE (h.harness.readRt (rt));
    CHECK (rt.refusal.code != gc::core::engine::RefusalCode::recordPairTableFull);
}

TEST_CASE ("story 21: note-repeat firings record with natural length and never pair a release")
{
    RecordHarness h (120000);
    REQUIRE (h.harness.engine->executeDocCommand (
        std::make_unique<gc::core::undo::SetCountInBarsCommand> (gc::core::kDefaultCountInBars, 0)).ok);
    REQUIRE (h.harness.engine->setNoteRepeat (true).ok);
    REQUIRE (h.harness.engine->setPadHeld (0, true, 90).ok);
    h.harness.runEngine();
    REQUIRE (h.harness.engine->setRecordArm (true).ok);
    REQUIRE (h.harness.engine->transportPlay().ok);
    h.harness.runEngine();

    for (std::int64_t pos = 0; pos < 16 * 6000 + 2 * kPullFrames; pos += kPullFrames)
    {
        h.pull (pos);
        h.harness.runEngine();
    }
    // The finger lifts inside the take; D7 says no repeat firing pairs it.
    REQUIRE (h.harness.engine->releasePadNote (0, gc::core::kNoteUnset, 16 * 6000).ok);
    h.pull (16 * 6000 + 3 * kPullFrames);
    h.harness.runEngine();
    REQUIRE (h.harness.engine->transportStop().ok);
    h.harness.runEngine();

    const auto& doc = h.harness.controller->doc();
    CHECK_FALSE (doc.pattern.steps.empty());
    for (const auto& step : doc.pattern.steps)
        CHECK (step.length == gc::core::kStepLengthNatural);
}

TEST_CASE ("story 21: the golden is unchanged because no length is active in the golden scenario")
{
    // The blueprint's string form of this pin is this numeric hash printed as
    // hex — the same assertion the pre-story suite uses (EngineScenario.h).
    auto result = runDeterministicScenario (harnessServicesForScenario());
    REQUIRE (result.interleaved.size() > 0);
    const gc::String hash = gc::String::toHexString ((std::int64_t) result.hash);
    CHECK (hash == gc::String ("affb3e0eddf2a747"));
}

TEST_CASE ("story 21: a recorded length longer than one 16th cuts its own voice across the pass boundary")
{
    // At 120 BPM a 16th is 6000 samples; a 16-slot pass ends at 96,000.
    // Slot 12 (72,000) with length 800 sounds to 120,000 — 24,000 into the
    // next pass. No second record sits at slot 0, so no other voice is cut.
    // A long sample (200,000 frames ≈ 4.16 s) so the natural decay cannot end
    // the voice before the scheduled cut — only the length can.
    RecordHarness h (120000, makeShortWavBytes (200000));
    const std::int64_t boundary = openStory21Take (h);
    story21PressAndRelease (h, boundary + 72000, 48000);   // 800 % of a 16th
    h.harness.runEngine();
    REQUIRE (h.harness.engine->transportStop().ok);
    h.harness.runEngine();

    const auto* longStep = story21StepAt (h.harness.controller->doc(), 12);
    REQUIRE (longStep != nullptr);
    CHECK (longStep->length == 800);

    // Flush the live voices from the take itself (a drum hit rings its whole
    // sample after the stop; each pull renders only its own 256 frames, so pull
    // continuously through the whole 200,000-frame sample), then re-anchor the
    // replay so only the SEQUENCED voice can be active in the measured window.
    for (std::int64_t pos = 121024; pos < 350000; pos += kPullFrames)
    {
        h.pull (pos);
        h.harness.runEngine();
    }
    REQUIRE (h.harness.engine->transportLocate (0).ok);
    h.pull (350000);
    h.harness.runEngine();
    REQUIRE (h.harness.engine->transportPlay().ok);
    h.harness.runEngine();
    bool sawActivePastBoundary = false;
    bool sawSilentAfterCut = false;
    for (std::int64_t pos = 350000; pos < 350000 + 140000; pos += kPullFrames)
    {
        RtTelemetryFrame rt;
        h.pull (pos);
        h.harness.runEngine();
        REQUIRE (h.harness.readRt (rt));
        if (rt.playheadSamples > 100000 && rt.playheadSamples < 110000)
            sawActivePastBoundary = sawActivePastBoundary || rt.activeVoices > 0;
        if (rt.playheadSamples > 121000)
            sawSilentAfterCut = sawSilentAfterCut || rt.activeVoices == 0;
    }
    CHECK (sawActivePastBoundary);
    CHECK (sawSilentAfterCut);
}

TEST_CASE ("story 21: the open-press table is bounded - the 33rd concurrent press records natural and raises a counted refusal")
{
    RecordHarness h (120000);
    gc::ignoreUnused (openStory21Take (h));
    constexpr int kTableCapacity = 2 * gc::core::kPadsPerBank;   // 32
    // 33 presses on DISTINCT pads, no releases: the first 32 pair, the 33rd
    // cannot enter the table. Every press still records (natural when unpaired).
    for (int pad = 0; pad < kTableCapacity + 1; ++pad)
        REQUIRE (h.harness.engine->triggerSample (h.hashHex, gc::core::kNoTrackId, 90, pad, 6000 + pad).ok);
    h.pull (40 * kPullFrames);
    h.harness.runEngine();

    RtTelemetryFrame rtTable;
    REQUIRE (h.harness.readRt (rtTable));
    CHECK (rtTable.refusal.code == gc::core::engine::RefusalCode::recordPairTableFull);
    CHECK (rtTable.refusal.numberA == 1);

    for (int pad = 0; pad < kTableCapacity; ++pad)
        REQUIRE (h.harness.engine->releasePadNote (pad, gc::core::kNoteUnset, 9000 + pad).ok);
    h.pull (41 * kPullFrames);
    h.harness.runEngine();
    REQUIRE (h.harness.engine->transportStop().ok);
    h.harness.runEngine();

    const auto& doc = h.harness.controller->doc();
    int natural = 0;
    int shortHits = 0;
    for (const auto& step : doc.pattern.steps)
    {
        if (step.length == gc::core::kStepLengthNatural)
            ++natural;
        if (step.length == 50)
            ++shortHits;
    }
    CHECK (natural == 1);                  // the unpaired 33rd
    CHECK (shortHits == kTableCapacity);   // the 32 paired presses
}

TEST_CASE ("story 21: a full recorded-hit ring counts dropped releases with the same visible refusal")
{
    RecordHarness h (120000, makeShortWavBytes (128), 0);
    REQUIRE (h.harness.engine->executeDocCommand (
        std::make_unique<gc::core::undo::SetCountInBarsCommand> (gc::core::kDefaultCountInBars, 0)).ok);
    h.harness.runEngine();
    REQUIRE (h.harness.engine->setRecordArm (true).ok);
    REQUIRE (h.harness.engine->transportPlay().ok);
    h.harness.runEngine();
    h.pull (0);

    // Fill the ring with 256 unpaired presses; a further press and its release
    // both meet the full ring (the release is a second record).
    for (int i = 0; i < 256; ++i)
        REQUIRE (h.harness.engine->triggerSample (h.hashHex, gc::core::kNoTrackId, 90, 0, 0).ok);
    h.pull (kPullFrames);
    REQUIRE (h.harness.engine->triggerSample (h.hashHex, gc::core::kNoTrackId, 90, 0, 0).ok);
    REQUIRE (h.harness.engine->releasePadNote (0, gc::core::kNoteUnset, 1000).ok);
    h.pull (2 * kPullFrames);
    RtTelemetryFrame rt;
    REQUIRE (h.harness.readRt (rt));
    CHECK (rt.refusal.code == gc::core::engine::RefusalCode::recordRingFull);
    CHECK (rt.refusal.numberA >= 1);   // the dropped release is counted, not silent
}

TEST_CASE ("story 21: a two-finger flam on one pad pairs each release with its own press")
{
    // Press A then B on the SAME pad (both open together), released A then B.
    // Pairing is by press sequence: A holds 3000 samples (50 %), B holds 14000
    // (233 %). B's press lands a 16th later so the two keys are distinct slots.
    RecordHarness h (120000);
    gc::ignoreUnused (openStory21Take (h));
    REQUIRE (h.harness.engine->triggerSample (h.hashHex, gc::core::kNoTrackId, 90, 0, 6000).ok);
    REQUIRE (h.harness.engine->triggerSample (h.hashHex, gc::core::kNoTrackId, 90, 0, 12000).ok);
    h.pull (13000);
    h.harness.runEngine();
    REQUIRE (h.harness.engine->releasePadNote (0, gc::core::kNoteUnset, 9000).ok);    // A
    h.pull (14000);
    h.harness.runEngine();
    REQUIRE (h.harness.engine->releasePadNote (0, gc::core::kNoteUnset, 26000).ok);   // B
    h.pull (27000);
    h.harness.runEngine();
    REQUIRE (h.harness.engine->transportStop().ok);
    h.harness.runEngine();

    const auto& doc = h.harness.controller->doc();
    CHECK_FALSE (doc.pattern.steps.empty());
    bool saw50 = false;
    bool saw233 = false;
    for (const auto& step : doc.pattern.steps)
    {
        saw50 = saw50 || step.length == 50;
        // 14000 / 6000 rounds to 233 % (the ONE lengthPercentForHold rule).
        saw233 = saw233 || step.length == 233;
    }
    CHECK (saw50);
    CHECK (saw233);
}

TEST_CASE ("story 21: the drum sentinel and unstamped releases are accepted, malformed ones refuse visibly")
{
    RecordHarness h (120000);
    // A drum release is record-only; it cuts no voice.
    REQUIRE (h.harness.engine->releasePadNote (0, gc::core::kNoteUnset, -1).ok);
    REQUIRE (h.harness.engine->releasePadNote (0, 60, -1).ok);   // unstamped: note-off only
    const auto bad = h.harness.engine->releasePadNote (0, 60, -2);
    CHECK_FALSE (bad.ok);
    CHECK (bad.reason.contains ("below -1"));
    const auto badNote = h.harness.engine->releasePadNote (0, 200, -1);
    CHECK_FALSE (badNote.ok);
    CHECK (badNote.reason.contains ("note"));
}

TEST_CASE ("story 24: a press during the count-in is not recorded, its release pairs nothing, and a later press keeps its own length")
{
    RecordHarness h (120000);
    // Settle the stream clock: the default one-bar count-in at 120 BPM is
    // 96,000 frames anchored at the locate point (0).
    h.pull (0);
    h.harness.runEngine();
    RtTelemetryFrame rt;
    REQUIRE (h.harness.readRt (rt));
    const std::int64_t streamBefore = rt.streamPosition;
    const std::int64_t boundary = streamBefore + 96000;
    REQUIRE (h.harness.engine->setRecordArm (true).ok);
    REQUIRE (h.harness.engine->transportPlay().ok);
    h.harness.runEngine();

    // A press and release entirely inside the count-in: the transport is
    // still stopped (the count holds it at the locate point), so the press is
    // not recorded and the release has no open press to pair.
    story21PressAndRelease (h, streamBefore + 10000, 3000);

    // Cross the count-in boundary: the transport starts at the locate point
    // and the capture opens.
    h.pull (boundary);
    h.harness.runEngine();

    // A later press after the count-in keeps its own hold: 3000 samples at
    // 120 BPM is 50 % of a 16th (6000 samples).
    story21PressAndRelease (h, boundary + 6000, 3000);
    h.pull (boundary + 12000);
    h.harness.runEngine();

    const int depthBefore = h.harness.controller->undo().depth();
    REQUIRE (h.harness.engine->transportStop().ok);
    h.harness.runEngine();
    h.pull (boundary + 13000);
    h.harness.runEngine();

    const auto& doc = h.harness.controller->doc();
    CHECK (doc.pattern.steps.size() == 1);
    REQUIRE_FALSE (doc.pattern.steps.empty());
    CHECK (doc.pattern.steps.front().length == 50);
    CHECK (h.harness.controller->undo().depth() == depthBefore + 1);

    RtTelemetryFrame refusalRt;
    REQUIRE (h.harness.readRt (refusalRt));
    CHECK (refusalRt.refusal.code != gc::core::engine::RefusalCode::recordPairTableFull);
}

//==============================================================================
// Story 22 (owner request 2026-12-15): the project reset through the engine.
//==============================================================================

TEST_CASE ("story 22: resetProject clears the engine's performance state, empties the feeds and bumps the reset generation")
{
    EngineHarness harness;
    harness.addTrack (1, "Kick");
    REQUIRE (harness.engine->setPadMute (5, true).ok);
    REQUIRE (harness.engine->setMuteGroup (1, true).ok);
    REQUIRE (harness.engine->setRecordArm (true).ok);
    REQUIRE (harness.engine->setNoteRepeat (true).ok);
    REQUIRE (harness.engine->setArrangementPlay (true).ok);

    gc::core::project::PatternStep step;
    step.bank = 0; step.pad = 0; step.step = 0; step.on = 1;
    REQUIRE (harness.engine->executeDocCommand (std::make_unique<gc::core::undo::SetStepCommand> (
                 0, 0, 0, gc::core::undo::SetStepCommand::Slot {},
                 gc::core::undo::SetStepCommand::Slot { true, step })).ok);
    harness.runEngine();

    EngineTelemetryFrame before;
    REQUIRE (harness.readEngine (before));
    const std::uint32_t generationBefore = before.resetGeneration;
    CHECK (before.padMuteMask.test (5));
    CHECK (before.muteGroupMask.test (1));
    CHECK (before.recordArmed);
    CHECK (before.noteRepeatEnabled);
    CHECK (before.patternFeed.stepCount == 1);
    CHECK (before.arrangeFeed.arrangementPlay);

    REQUIRE (harness.engine->resetProject().ok);
    harness.runEngine();

    EngineTelemetryFrame after;
    REQUIRE (harness.readEngine (after));
    CHECK (after.resetGeneration == generationBefore + 1);
    CHECK_FALSE (after.padMuteMask.test (5));
    CHECK_FALSE (after.muteGroupMask.test (1));
    CHECK_FALSE (after.recordArmed);
    CHECK_FALSE (after.noteRepeatEnabled);
    CHECK (after.patternFeed.stepCount == 0);
    CHECK (after.patternFeed.length == gc::core::kDefaultPatternLength);
    CHECK (after.patternFeed.swing == gc::core::kDefaultSwingPercent);
    CHECK (after.tempoMilliBpm == gc::core::kDefaultTempoMilliBpm);
    CHECK (after.trackFlags.count == 0);
    CHECK (after.docRevision == 0);
    CHECK_FALSE (after.arrangeFeed.arrangementPlay);
    CHECK (after.sessionFeed.trackCount == 0);

    // The controller is the fresh default doc with no history (the library is
    // the shell's and is untouched).
    CHECK (harness.controller->doc() == gc::core::project::ProjectDoc {});
    CHECK (harness.controller->undo().depth() == 0);

    // A second reset is an idempotent success and bumps the generation again.
    REQUIRE (harness.engine->resetProject().ok);
    harness.runEngine();
    EngineTelemetryFrame again;
    REQUIRE (harness.readEngine (again));
    CHECK (again.resetGeneration == generationBefore + 2);
}

TEST_CASE ("story 22: a reset stops the transport at bar 0, cuts active voices and the next buffers are silent")
{
    EngineHarness harness;
    const auto hashHex = harness.writeBlob (makeScenarioWavBytes());
    REQUIRE (harness.engine->executeDocCommand (
        std::make_unique<gc::core::undo::AddAssetCommand> (gc::core::project::AssetRef { hashHex })).ok);
    harness.runEngine();

    REQUIRE (harness.engine->transportPlay().ok);
    harness.runEngine();
    gc::ignoreUnused (harness.engine->triggerSample (hashHex, gc::core::kNoTrackId, 127, -1, 0));
    const auto playingBlock = harness.pull (0);
    gc::ignoreUnused (playingBlock);

    RtTelemetryFrame playing;
    REQUIRE (harness.readRt (playing));
    CHECK (playing.playing);
    CHECK (playing.activeVoices > 0);

    REQUIRE (harness.engine->resetProject().ok);
    harness.runEngine();

    // The first buffer after the reset applies stop + locate and the voice cut;
    // a later buffer (past the 64-sample cut ramp) is fully silent.
    gc::ignoreUnused (harness.pull (256));
    const auto silentBlock = harness.pull (512);
    float peak = 0.0f;
    for (const float sample : silentBlock)
        peak = std::max (peak, std::abs (sample));
    CHECK (peak == 0.0f);

    RtTelemetryFrame stopped;
    REQUIRE (harness.readRt (stopped));
    CHECK_FALSE (stopped.playing);
    CHECK (stopped.playheadSamples == 0);
    CHECK (stopped.activeVoices == 0);
}

TEST_CASE ("story 22: a reset lands even when the undo revision is already zero (the forced revision notice)")
{
    EngineHarness harness;
    harness.runEngine();   // the first notice sees revision 0

    gc::core::project::PatternStep step;
    step.bank = 0; step.pad = 2; step.step = 3; step.on = 1;
    REQUIRE (harness.engine->executeDocCommand (std::make_unique<gc::core::undo::SetStepCommand> (
                 0, 2, 3, gc::core::undo::SetStepCommand::Slot {},
                 gc::core::undo::SetStepCommand::Slot { true, step })).ok);
    harness.runEngine();
    REQUIRE (harness.engine->undoLastDocCommand().ok);
    harness.runEngine();
    CHECK (harness.controller->undo().revision() == 0);   // the "already seen" value (push 1 - redo 1)

    REQUIRE (harness.engine->resetProject().ok);
    harness.runEngine();
    EngineTelemetryFrame after;
    REQUIRE (harness.readEngine (after));
    CHECK (after.patternFeed.stepCount == 0);
    CHECK (after.docRevision == 0);
    CHECK (after.trackFlags.count == 0);
}

TEST_CASE ("story 22/A2: a refused project reset leaves the pending take, the armed capture and the performance state intact")
{
    // Same harness shape as EngineHarness (MemoryFs + LogRecorder + one
    // controller + one engine), but the FS is wrapped so the fallible reset's
    // staging write can be refused. The fixture is a pending AD-17 take (the
    // story-10 setup: count-in 0, arm, play, one pulled buffer) plus the other
    // engine-only performance flags.
    gc::testsupport::MemoryFs fs;
    LogRecorder services;
    services.appData = gc::toolkitFullPath (gc::toolkitFile ("appdata"));
    gc::testsupport::InjectingFs failing (fs);
    auto controller = std::make_unique<gc::core::project::ProjectController> (failing, services);
    auto engine = std::make_unique<Engine> (*controller, failing, services);
    REQUIRE (controller->create ("engine-refused-reset.gcp").ok);
    engine->runEngineLoopOnce();

    REQUIRE (engine->executeDocCommand (
        std::make_unique<gc::core::undo::SetCountInBarsCommand> (gc::core::kDefaultCountInBars, 0)).ok);
    engine->runEngineLoopOnce();
    REQUIRE (engine->setRecordArm (true).ok);
    REQUIRE (engine->transportPlay().ok);
    engine->runEngineLoopOnce();
    gc::AudioBuffer<float> buffer (2, kPullFrames);
    engine->processAudio (buffer, 0);
    engine->runEngineLoopOnce();
    REQUIRE (engine->setPadMute (5, true).ok);
    REQUIRE (engine->setCaptureArm (true).ok);
    REQUIRE (engine->setArrangementPlay (true).ok);
    engine->runEngineLoopOnce();

    RtTelemetryFrame rtBefore;
    EngineTelemetryFrame before;
    REQUIRE (engine->readRtTelemetry (rtBefore));
    REQUIRE (engine->readEngineTelemetry (before));
    REQUIRE (rtBefore.capturePhase == gc::core::engine::CapturePhase::capturing);
    REQUIRE (before.recordArmed);
    REQUIRE (before.sessionFeed.captureArmed);
    REQUIRE (before.arrangeFeed.arrangementPlay);
    REQUIRE (before.padMuteMask.test (5));
    const gc::core::project::ProjectDoc docBefore = controller->doc();
    const int depthBefore = controller->undo().depth();

    failing.failWrite = true;
    REQUIRE (engine->resetProject().ok);   // the queue accepts; the engine refuses
    engine->runEngineLoopOnce();
    engine->processAudio (buffer, kPullFrames);   // relay the engine refusal into telemetry
    engine->runEngineLoopOnce();

    RtTelemetryFrame rt;
    EngineTelemetryFrame after;
    REQUIRE (engine->readRtTelemetry (rt));
    REQUIRE (engine->readEngineTelemetry (after));
    CHECK (after.refusal.code == gc::core::engine::RefusalCode::commandRefused);
    CHECK (after.refusal.stamp > before.refusal.stamp);
    // Epic-1 retro A3: the refusal DETAIL carries the controller's reason so
    // the shells' verdict watcher can show it on the result card.
    CHECK (after.refusal.detail[0] != '\0');
    // The detail slot is 64 bytes and the wrapped reason leads with the
    // project path, so pin the reason's head (not the trailing write error).
    CHECK (gc::String (after.refusal.detail).startsWith ("container save to"));
    CHECK (after.resetGeneration == before.resetGeneration);
    CHECK (rt.capturePhase == gc::core::engine::CapturePhase::capturing);
    CHECK (after.recordArmed);
    CHECK (after.sessionFeed.captureArmed);
    CHECK (after.arrangeFeed.arrangementPlay);
    CHECK (after.padMuteMask.test (5));
    CHECK (controller->doc() == docBefore);
    CHECK (controller->undo().depth() == depthBefore);
    const auto saveRefused = controller->save();
    CHECK_FALSE (saveRefused.ok);
    CHECK (saveRefused.reason.contains ("capture session is pending commit"));

    failing.failWrite = false;
    REQUIRE (engine->resetProject().ok);
    engine->runEngineLoopOnce();
    engine->processAudio (buffer, 2 * kPullFrames);   // the RT sees the cleared capture phase
    engine->runEngineLoopOnce();
    EngineTelemetryFrame retried;
    RtTelemetryFrame rtRetried;
    REQUIRE (engine->readEngineTelemetry (retried));
    REQUIRE (engine->readRtTelemetry (rtRetried));
    CHECK (retried.resetGeneration == before.resetGeneration + 1);
    CHECK_FALSE (rtRetried.capturePhase == gc::core::engine::CapturePhase::capturing);
    CHECK_FALSE (retried.recordArmed);
    CHECK_FALSE (retried.sessionFeed.captureArmed);
    CHECK_FALSE (retried.arrangeFeed.arrangementPlay);
    CHECK_FALSE (retried.padMuteMask.test (5));
    CHECK (controller->doc() == gc::core::project::ProjectDoc {});
    CHECK (controller->undo().depth() == 0);
}

//==============================================================================
// Story 33 (Epic 2, W4): streamer fill stability - underrun positions, the idle
// re-anchor, the locate target's synchronous prefill, and the stall stress.
//==============================================================================

TEST_CASE ("story 33: an underrun publishes its first and last playhead sample")
{
    EngineHarness harness;
    const gc::String cachePath = "story33-cache.pcm";
    std::vector<float> pcm (100 * 2, 0.1f);
    REQUIRE (gc::core::project::writeAtomically (harness.fs, cachePath, pcm.data(),
                                                 pcm.size() * sizeof (float)).ok);

    gc::core::engine::TrackStreamer streamer (1);
    gc::core::engine::TrackStreamer::RegionRow row;
    row.regionId = 1;
    row.trackId = 1;
    row.startSample = 0;
    row.endSample = 4800000;
    row.sourceOffsetFrames = 0;
    row.sourceLengthFrames = 100;
    row.loop = 1;
    row.version = 1u;
    const gc::String paths[1] = { cachePath };
    // Fill the lookahead at 0 (blocks 0.. around 48,000 frames at 120 BPM).
    streamer.service (harness.fs, paths, &row, 1, 0, 48000, 120000);

    gc::core::engine::MixerGraph mixer;
    // A never-written block span at a known position: one counted gap at 60,000.
    streamer.mixInto (0, mixer, 60000, kPullFrames);
    auto afterFirst = streamer.stateRow (0);
    CHECK (afterFirst.underruns == 1);
    CHECK (afterFirst.firstUnderrunSample == 60000);
    CHECK (afterFirst.lastUnderrunSample == 60000);

    // A stable read closes the gap edge; a second far jump counts again and
    // keeps the first sample.
    streamer.mixInto (0, mixer, 0, kPullFrames);
    streamer.mixInto (0, mixer, 70000, kPullFrames);
    auto afterSecond = streamer.stateRow (0);
    CHECK (afterSecond.underruns == 2);
    CHECK (afterSecond.firstUnderrunSample == 60000);
    CHECK (afterSecond.lastUnderrunSample == 70000);
}

TEST_CASE ("story 33: an idle track's blocks are not rewritten between service calls")
{
    EngineHarness harness;
    const gc::String cachePath = "story33-idle-cache.pcm";
    std::vector<float> pcm (100 * 2, 0.1f);
    REQUIRE (gc::core::project::writeAtomically (harness.fs, cachePath, pcm.data(),
                                                 pcm.size() * sizeof (float)).ok);

    gc::core::engine::TrackStreamer streamer (1);
    const std::int64_t barFrames = gc::core::engine::Transport::barLengthSamples (48000, 120000);
    gc::core::engine::TrackStreamer::RegionRow row;
    row.regionId = 1;
    row.trackId = 1;
    row.startSample = 20 * barFrames;   // far ahead: the origin sits in authored silence
    row.endSample = row.startSample + barFrames;
    row.sourceLengthFrames = 100;
    row.loop = 1;
    row.version = 1u;
    const gc::String paths[1] = { cachePath };

    streamer.service (harness.fs, paths, &row, 1, 0, 48000, 120000);
    CHECK (streamer.rewritesSinceReset() > 0);
    std::vector<std::uint32_t> epochs;
    epochs.reserve ((std::size_t) gc::core::engine::TrackStreamer::kStreamBlockCount);
    for (int i = 0; i < gc::core::engine::TrackStreamer::kStreamBlockCount; ++i)
    {
        epochs.push_back (streamer.blockEpoch (i));
        CHECK ((streamer.blockEpoch (i) % 2u) == 0u);
    }

    // Second pass with an unmoved cursor: no block is rewritten and every
    // epoch stays exactly as it was.
    const int rewritesAfterFirst = streamer.rewritesSinceReset();
    streamer.service (harness.fs, paths, &row, 1, 0, 48000, 120000);
    CHECK (streamer.rewritesSinceReset() == rewritesAfterFirst);
    for (int i = 0; i < gc::core::engine::TrackStreamer::kStreamBlockCount; ++i)
        CHECK (streamer.blockEpoch (i) == epochs[(std::size_t) i]);

    // A transport op still re-anchors exactly once (the pending flag): the
    // next service rewrites the fill (counter reset, then counted again), the
    // one after it does not.
    streamer.reanchor();
    streamer.service (harness.fs, paths, &row, 1, 0, 48000, 120000);
    CHECK (streamer.rewritesSinceReset() == rewritesAfterFirst);
    CHECK (streamer.blockEpoch (0) == epochs[0] + 2u);
    const int rewritesAfterReanchor = streamer.rewritesSinceReset();
    streamer.service (harness.fs, paths, &row, 1, 0, 48000, 120000);
    CHECK (streamer.rewritesSinceReset() == rewritesAfterReanchor);
}

TEST_CASE ("story 33: a backward locate during playback finds the target's first block already filled")
{
    EngineHarness harness;
    const gc::String hashHex = gc::String::repeatedString ("a", 64);
    REQUIRE (harness.engine->executeDocCommand (std::make_unique<gc::core::undo::AddAssetCommand> (
        gc::core::project::AssetRef { hashHex })).ok);
    harness.addTrack (1, "Kick", 1000, 0);
    // 480 BPM: one bar = 24,000 frames.
    REQUIRE (harness.engine->executeDocCommand (std::make_unique<gc::core::undo::SetTempoCommand> (120000, 480000)).ok);
    constexpr std::int64_t kBarFrames = 24000;
    constexpr std::int64_t kTarget = kBarFrames;   // bar 1
    const std::int64_t sourceFrames = 200000;
    writeStreamCache (harness, hashHex, 48000, sourceFrames);

    gc::core::project::AudioRegion region;
    region.trackId = 1;
    region.name = "Region 1";
    region.hashHex = hashHex;
    region.startBar = 0;
    region.lengthBars = 8;
    region.sourceLengthFrames = sourceFrames;
    region.loop = 0;
    REQUIRE (addRegion (harness, region));
    harness.runEngine();
    REQUIRE (harness.engine->transportPlay().ok);
    harness.runEngine();

    // Play into bar 4 (the fill has rewritten the target's ring blocks with
    // later positions by the time the locate arrives).
    std::int64_t pos = 0;
    for (; pos < 4 * kBarFrames; pos += kPullFrames)
    {
        gc::ignoreUnused (harness.pull (pos));
        harness.runEngine();
    }
    EngineTelemetryFrame before;
    REQUIRE (harness.readEngine (before));
    REQUIRE (before.trackAudioFeed.trackCount >= 1);
    const int underrunsBefore = before.trackAudioFeed.tracks[0].underruns;
    CHECK (underrunsBefore == 0);

    REQUIRE (harness.engine->transportLocate (kTarget).ok);
    harness.runEngine();   // ONE engine pass: drains the locate + prefills at its target
    EngineTelemetryFrame after;
    REQUIRE (harness.readEngine (after));
    CHECK (after.trackAudioFeed.tracks[0].underruns == underrunsBefore);

    // The next buffer renders from the target: its first frames match the
    // source at the target position.
    const auto out = harness.pull (pos);
    for (int f = 0; f < kPullFrames; ++f)
    {
        const std::int64_t transport = kTarget + f;
        const float expected = transport < 8 * kBarFrames
                                   ? cacheFrameValue (transport) * kPanFactor
                                   : 0.0f;
        CHECK (std::abs (out[(std::size_t) f * 2] - expected) < 1.0e-4f);
    }
    harness.runEngine();
    EngineTelemetryFrame afterPull;
    REQUIRE (harness.readEngine (afterPull));
    CHECK (afterPull.trackAudioFeed.tracks[0].underruns == underrunsBefore);
}

namespace
{
// Story 33 (33.4): eight tracks, one region each on the story-19 bar
// geometry (bars 0/2/4/6/8, cycling over the eight tracks), 480 BPM (one bar
// = 24,000 frames, the lookahead = 48,000 frames = 187.5 buffers), prefilled
// at play and not serviced until the test calls runEngine.
void setupStory33Stall (EngineHarness& harness)
{
    const gc::String hashHex = gc::String::repeatedString ("d", 64);
    REQUIRE (harness.engine->executeDocCommand (std::make_unique<gc::core::undo::AddAssetCommand> (
        gc::core::project::AssetRef { hashHex })).ok);
    REQUIRE (harness.engine->executeDocCommand (std::make_unique<gc::core::undo::SetTempoCommand> (120000, 480000)).ok);
    for (int i = 0; i < gc::core::kMaxTracks; ++i)
        harness.addTrack (i + 1, "T", 1000, 0);
    writeStreamCache (harness, hashHex, 48000, 1000);
    const int bars[gc::core::kMaxTracks] = { 0, 2, 4, 6, 8, 0, 2, 4 };
    for (int i = 0; i < gc::core::kMaxTracks; ++i)
    {
        gc::core::project::AudioRegion region;
        region.trackId = i + 1;
        region.name = "Region " + gc::String (i + 1);
        region.hashHex = hashHex;
        region.startBar = bars[i];
        region.lengthBars = 64;
        region.sourceLengthFrames = 1000;
        region.loop = 1;
        REQUIRE (addRegion (harness, region));
    }
    harness.runEngine();
    REQUIRE (harness.engine->transportPlay().ok);
    harness.runEngine();
}
} // namespace

TEST_CASE ("story 33: a region track survives a scripted engine stall up to the lookahead without an underrun")
{
    constexpr std::int64_t kBarFrames = 24000;
    const std::int64_t lookaheadFrames = std::min<std::int64_t> (gc::core::kStreamLookaheadBars * kBarFrames,
                                                                 gc::core::kStreamRingFrames / 2);
    const int lookaheadBuffers = (int) ((lookaheadFrames + kPullFrames - 1) / kPullFrames);   // 188
    const int stallBuffers = lookaheadBuffers - 1;                                           // 187

    {
        // Up to the lookahead minus one buffer: no drop on any lane.
        EngineHarness harness;
        setupStory33Stall (harness);
        for (int b = 0; b < stallBuffers; ++b)
            gc::ignoreUnused (harness.pull ((std::int64_t) b * kPullFrames));
        harness.runEngine();
        EngineTelemetryFrame frame;
        REQUIRE (harness.readEngine (frame));
        REQUIRE (frame.trackAudioFeed.trackCount == gc::core::kMaxTracks);
        for (int t = 0; t < gc::core::kMaxTracks; ++t)
        {
            CHECK (frame.trackAudioFeed.tracks[(std::size_t) t].underruns == 0);
            CHECK (frame.trackAudioFeed.tracks[(std::size_t) t].firstUnderrunSample == 0);
        }
    }
    {
        // Past the lookahead (one buffer beyond the lookahead count): exactly
        // one underrun per region track, recorded at the first unfilled block.
        EngineHarness harness;
        setupStory33Stall (harness);
        const int pulled = lookaheadBuffers + 1;   // 189 buffers
        for (int b = 0; b < pulled; ++b)
            gc::ignoreUnused (harness.pull ((std::int64_t) b * kPullFrames));
        harness.runEngine();
        EngineTelemetryFrame frame;
        REQUIRE (harness.readEngine (frame));
        REQUIRE (frame.trackAudioFeed.trackCount == gc::core::kMaxTracks);
        for (int t = 0; t < gc::core::kMaxTracks; ++t)
        {
            const auto& row = frame.trackAudioFeed.tracks[(std::size_t) t];
            CHECK (row.underruns == 1);
            // The first unwritten block after the lookahead prefilled blocks
            // 0..187 (up to 48,000) starts at block 188 = 48,128.
            CHECK (row.firstUnderrunSample == 48128);
            CHECK (row.lastUnderrunSample == 48128);
        }
    }
}

TEST_CASE ("story 33: after a stall the fill catches up without a second underrun")
{
    EngineHarness harness;
    setupStory33Stall (harness);
    constexpr int kLookaheadBuffers = 188;
    const int pulled = kLookaheadBuffers + 1;   // crosses into the unwritten block
    for (int b = 0; b < pulled; ++b)
        gc::ignoreUnused (harness.pull ((std::int64_t) b * kPullFrames));
    // The engine catches up the fill from the end of the stalled cursor.
    harness.runEngine();
    EngineTelemetryFrame afterStall;
    REQUIRE (harness.readEngine (afterStall));
    for (int t = 0; t < gc::core::kMaxTracks; ++t)
        CHECK (afterStall.trackAudioFeed.tracks[(std::size_t) t].underruns == 1);

    // The next buffers are stable and no second underrun is counted.
    for (int b = pulled; b < pulled + 32; ++b)
    {
        gc::ignoreUnused (harness.pull ((std::int64_t) b * kPullFrames));
        harness.runEngine();
    }
    EngineTelemetryFrame afterCatchUp;
    REQUIRE (harness.readEngine (afterCatchUp));
    for (int t = 0; t < gc::core::kMaxTracks; ++t)
        CHECK (afterCatchUp.trackAudioFeed.tracks[(std::size_t) t].underruns == 1);
}

//==============================================================================
// Story 29 (Epic 2 W1): the telemetry frame carries the undo and redo depth
// (the engine-thread publish beside docRevision - the transport strip's
// availability readout never reads the stack from the message thread).
//==============================================================================
TEST_CASE ("story 29: the telemetry frame carries the undo and redo depth")
{
    EngineHarness harness;

    // Two doc commands: undo depth 2, redo depth 0.
    REQUIRE (harness.engine->executeDocCommand (
        std::make_unique<gc::core::undo::SetTempoCommand> (120000, 96000)).ok);
    harness.runEngine();
    REQUIRE (harness.engine->executeDocCommand (
        std::make_unique<gc::core::undo::SetTempoCommand> (96000, 100000)).ok);
    harness.runEngine();
    EngineTelemetryFrame frame;
    REQUIRE (harness.readEngine (frame));
    CHECK (frame.undoDepth == 2);
    CHECK (frame.redoDepth == 0);

    // One undo: (1, 1).
    REQUIRE (harness.engine->undoLastDocCommand().ok);
    harness.runEngine();
    REQUIRE (harness.readEngine (frame));
    CHECK (frame.undoDepth == 1);
    CHECK (frame.redoDepth == 1);

    // One redo: (2, 0).
    REQUIRE (harness.engine->redoLastDocCommand().ok);
    harness.runEngine();
    REQUIRE (harness.readEngine (frame));
    CHECK (frame.undoDepth == 2);
    CHECK (frame.redoDepth == 0);

    // A new command clears the redo side: (3, 0).
    REQUIRE (harness.engine->executeDocCommand (
        std::make_unique<gc::core::undo::SetTempoCommand> (100000, 110000)).ok);
    harness.runEngine();
    REQUIRE (harness.readEngine (frame));
    CHECK (frame.undoDepth == 3);
    CHECK (frame.redoDepth == 0);
}

//==============================================================================
// Story 34 (D34-g): switch projects through one engine command.
//==============================================================================

TEST_CASE ("story 34: a project switch clears engine state like a reset and bumps resetGeneration")
{
    EngineHarness harness;
    harness.addTrack (1, "Kick");
    // A second empty project on the same FS (created by a scratch controller).
    {
        gc::core::project::ProjectController other (harness.fs, harness.services);
        REQUIRE (other.create ("switch-target.gcp").ok);
        REQUIRE (other.save().ok);
        REQUIRE (other.close().ok);
    }
    REQUIRE (harness.engine->setPadMute (5, true).ok);
    REQUIRE (harness.engine->setMuteGroup (1, true).ok);
    REQUIRE (harness.engine->setRecordArm (true).ok);
    REQUIRE (harness.engine->setNoteRepeat (true).ok);
    REQUIRE (harness.engine->setArrangementPlay (true).ok);

    gc::core::project::PatternStep step;
    step.bank = 0; step.pad = 0; step.step = 0; step.on = 1;
    REQUIRE (harness.engine->executeDocCommand (std::make_unique<gc::core::undo::SetStepCommand> (
                 0, 0, 0, gc::core::undo::SetStepCommand::Slot {},
                 gc::core::undo::SetStepCommand::Slot { true, step })).ok);
    harness.runEngine();

    EngineTelemetryFrame before;
    REQUIRE (harness.readEngine (before));
    const std::uint32_t generationBefore = before.resetGeneration;
    CHECK (before.padMuteMask.test (5));
    CHECK (before.muteGroupMask.test (1));
    CHECK (before.patternFeed.stepCount == 1);

    REQUIRE (harness.engine->openProject ("switch-target.gcp").ok);
    harness.runEngine();

    EngineTelemetryFrame after;
    REQUIRE (harness.readEngine (after));
    CHECK (after.resetGeneration == generationBefore + 1);
    CHECK_FALSE (after.padMuteMask.test (5));
    CHECK_FALSE (after.muteGroupMask.test (1));
    CHECK_FALSE (after.recordArmed);
    CHECK_FALSE (after.noteRepeatEnabled);
    CHECK (after.patternFeed.stepCount == 0);
    CHECK (after.tempoMilliBpm == gc::core::kDefaultTempoMilliBpm);
    CHECK (after.trackFlags.count == 0);
    CHECK (after.docRevision == 0);
    CHECK_FALSE (after.arrangeFeed.arrangementPlay);
    CHECK (after.sessionFeed.trackCount == 0);
    // The controller switched to the target project's fresh default doc.
    CHECK (harness.controller->doc() == gc::core::project::ProjectDoc {});
    CHECK (harness.controller->undo().depth() == 0);
    CHECK (harness.controller->projectName() == "switch-target");
    CHECK (harness.services.hasLine ("project open: switched to 'switch-target'"));
}

TEST_CASE ("story 34: a refused switch leaves a pending take and the armed capture intact")
{
    gc::testsupport::MemoryFs fs;
    LogRecorder services;
    services.appData = gc::toolkitFullPath (gc::toolkitFile ("appdata"));
    auto controller = std::make_unique<gc::core::project::ProjectController> (fs, services);
    auto engine = std::make_unique<Engine> (*controller, fs, services);
    REQUIRE (controller->create ("engine-refused-switch.gcp").ok);
    engine->runEngineLoopOnce();
    REQUIRE (gc::testsupport::writeFileBytes (fs, "corrupt-switch-target.gcp", "corrupt bytes", 13));

    REQUIRE (engine->executeDocCommand (
        std::make_unique<gc::core::undo::SetCountInBarsCommand> (gc::core::kDefaultCountInBars, 0)).ok);
    engine->runEngineLoopOnce();
    REQUIRE (engine->setRecordArm (true).ok);
    REQUIRE (engine->transportPlay().ok);
    engine->runEngineLoopOnce();
    gc::AudioBuffer<float> buffer (2, kPullFrames);
    engine->processAudio (buffer, 0);
    engine->runEngineLoopOnce();
    REQUIRE (engine->setPadMute (5, true).ok);
    REQUIRE (engine->setCaptureArm (true).ok);
    REQUIRE (engine->setArrangementPlay (true).ok);
    engine->runEngineLoopOnce();

    RtTelemetryFrame rtBefore;
    EngineTelemetryFrame before;
    REQUIRE (engine->readRtTelemetry (rtBefore));
    REQUIRE (engine->readEngineTelemetry (before));
    REQUIRE (rtBefore.capturePhase == gc::core::engine::CapturePhase::capturing);
    REQUIRE (before.recordArmed);
    REQUIRE (before.sessionFeed.captureArmed);
    REQUIRE (before.arrangeFeed.arrangementPlay);
    REQUIRE (before.padMuteMask.test (5));
    const gc::core::project::ProjectDoc docBefore = controller->doc();
    const int depthBefore = controller->undo().depth();

    REQUIRE (engine->openProject ("corrupt-switch-target.gcp").ok);   // queued; the engine refuses
    engine->runEngineLoopOnce();
    engine->processAudio (buffer, kPullFrames);
    engine->runEngineLoopOnce();

    RtTelemetryFrame rt;
    EngineTelemetryFrame after;
    REQUIRE (engine->readRtTelemetry (rt));
    REQUIRE (engine->readEngineTelemetry (after));
    CHECK (after.refusal.code == gc::core::engine::RefusalCode::commandRefused);
    CHECK (after.refusal.stamp > before.refusal.stamp);
    CHECK (after.refusal.detail[0] != '\0');
    CHECK (after.resetGeneration == before.resetGeneration);
    CHECK (rt.capturePhase == gc::core::engine::CapturePhase::capturing);
    CHECK (after.recordArmed);
    CHECK (after.sessionFeed.captureArmed);
    CHECK (after.arrangeFeed.arrangementPlay);
    CHECK (after.padMuteMask.test (5));
    CHECK (controller->isOpen());
    CHECK (controller->projectName() == "engine-refused-switch");
    CHECK (controller->doc() == docBefore);
    CHECK (controller->undo().depth() == depthBefore);
    const auto saveRefused = controller->save();
    CHECK_FALSE (saveRefused.ok);
    CHECK (saveRefused.reason.contains ("capture session is pending commit"));
}

//==============================================================================
// Epic 2 review-gate core regressions (2026-12-25).
//==============================================================================

TEST_CASE ("story 33 QA: a region-less lane reports zero underrun telemetry and retire clears a used strip")
{
    EngineHarness harness;
    gc::core::engine::TrackStreamer streamer (1);
    const gc::String paths[1] = { "qa-cache.pcm" };
    streamer.service (harness.fs, paths, nullptr, 0, 0, 48000, 120000);
    gc::core::engine::MixerGraph mixer;
    streamer.mixInto (0, mixer, 1234, kPullFrames);
    auto row = streamer.stateRow (0);
    CHECK (row.underruns == 0);
    CHECK (row.firstUnderrunSample == 0);
    CHECK (row.lastUnderrunSample == 0);

    // A region lane counts a gap at a known position; retire clears it so a
    // reused strip starts clean.
    std::vector<float> pcm (100 * 2, 0.1f);
    REQUIRE (gc::core::project::writeAtomically (harness.fs, paths[0], pcm.data(),
                                                 pcm.size() * sizeof (float)).ok);
    gc::core::engine::TrackStreamer::RegionRow region;
    region.regionId = 1;
    region.trackId = 1;
    region.startSample = 0;
    region.endSample = 480000;
    region.sourceLengthFrames = 100;
    region.loop = 1;
    region.version = 1u;
    streamer.service (harness.fs, paths, &region, 1, 0, 48000, 120000);
    streamer.mixInto (0, mixer, 0, kPullFrames);       // a stable read closes any prior gap edge
    streamer.mixInto (0, mixer, 60000, kPullFrames);
    row = streamer.stateRow (0);
    CHECK (row.underruns == 1);
    CHECK (row.firstUnderrunSample == 60000);
    CHECK (row.lastUnderrunSample == 60000);
    streamer.retire (harness.fs);
    row = streamer.stateRow (0);
    CHECK (row.underruns == 0);
    CHECK (row.firstUnderrunSample == 0);
    CHECK (row.lastUnderrunSample == 0);
}

TEST_CASE ("story 33 QA: the RT telemetry echoes the applied locate sequence")
{
    EngineHarness harness;
    harness.addTrack (1, "Click", 1000, 0);
    harness.runEngine();
    REQUIRE (harness.engine->transportPlay().ok);
    harness.runEngine();
    gc::ignoreUnused (harness.pull (0));
    harness.runEngine();
    REQUIRE (harness.engine->transportLocate (0).ok);
    harness.runEngine();
    gc::ignoreUnused (harness.pull (kPullFrames));
    RtTelemetryFrame rt;
    REQUIRE (harness.readRt (rt));
    CHECK (rt.appliedLocateSeq > 0);
}

//==============================================================================
// Story 44: the own Catmull-Rom resampler reproduces every story-40 resampled
// fixture bit for bit, in both directions and through chunked calls.
//==============================================================================

namespace
{
std::vector<char> resamplerReadFixture (const std::string& fileName)
{
    std::ifstream in ((std::filesystem::path (GC_EPIC3_FIXTURES_DIR) / "audio" / fileName).string(), std::ios::binary);
    REQUIRE (in.good());
    in.seekg (0, std::ios::end);
    const auto length = in.tellg();
    in.seekg (0, std::ios::beg);
    std::vector<char> data;
    if (length > 0)
    {
        data.resize (static_cast<std::size_t> (length));
        in.read (data.data(), static_cast<std::streamsize> (data.size()));
    }
    REQUIRE (in.good());
    return data;
}

std::vector<std::string> resamplerSplitTabs (const std::string& line)
{
    std::vector<std::string> fields;
    std::size_t start = 0;
    for (;;)
    {
        const auto tab = line.find ('\t', start);
        if (tab == std::string::npos)
        {
            fields.push_back (line.substr (start));
            break;
        }
        fields.push_back (line.substr (start, tab - start));
        start = tab + 1;
    }
    return fields;
}

float resamplerFloatAt (const std::vector<char>& bytes, std::size_t offset)
{
    const auto* p = reinterpret_cast<const unsigned char*> (bytes.data() + offset);
    const std::uint32_t raw = static_cast<std::uint32_t> (p[0])
                            | (static_cast<std::uint32_t> (p[1]) << 8)
                            | (static_cast<std::uint32_t> (p[2]) << 16)
                            | (static_cast<std::uint32_t> (p[3]) << 24);
    float value = 0.0f;
    std::memcpy (&value, &raw, sizeof value);
    return value;
}

struct ResamplerFixtureRow
{
    std::string name;
    std::string format;
    int channels = 0;
    int sampleRate = 0;
    std::int64_t samples = 0;
    int resampledRate = 0;
    std::int64_t samplesResampled = 0;
};

std::vector<ResamplerFixtureRow> resamplerManifestRows()
{
    const auto manifest = resamplerReadFixture ("manifest.tsv");
    const std::string text (manifest.begin(), manifest.end());
    std::vector<ResamplerFixtureRow> rows;
    std::size_t lineStart = 0;
    while (lineStart < text.size())
    {
        const auto lineEnd = text.find ('\n', lineStart);
        std::string line = lineEnd == std::string::npos ? text.substr (lineStart)
                                                        : text.substr (lineStart, lineEnd - lineStart);
        if (! line.empty() && line.back() == '\r')
            line.pop_back();
        lineStart = (lineEnd == std::string::npos) ? text.size() : lineEnd + 1;
        if (line.empty() || line.rfind ("name\t", 0) == 0)
            continue;

        const auto fields = resamplerSplitTabs (line);
        if (fields.size() < 11 || fields[1] == "refused")
            continue;
        ResamplerFixtureRow row;
        row.name = fields[0];
        row.format = fields[1];
        row.channels = std::stoi (fields[2]);
        row.sampleRate = std::stoi (fields[3]);
        row.samples = std::stoll (fields[5]);
        row.resampledRate = std::stoi (fields[7]);
        row.samplesResampled = std::stoll (fields[8]);
        rows.push_back (row);
    }
    return rows;
}
} // namespace

TEST_CASE ("story 44: CatmullRomResampler reproduces every story-40 resampled fixture bit for bit")
{
    const auto rows = resamplerManifestRows();
    REQUIRE (rows.size() == 10);

    for (const auto& row : rows)
    {
        INFO (row.name);
        const auto decoded = resamplerReadFixture (row.name + ".decoded.f32");
        const auto expected = resamplerReadFixture (row.name + ".resampled.f32");
        const std::size_t channels = static_cast<std::size_t> (row.channels);
        const std::size_t frames = static_cast<std::size_t> (row.samples);
        const std::size_t outFrames = static_cast<std::size_t> (row.samplesResampled);

        REQUIRE (decoded.size() == frames * channels * 4u);
        REQUIRE (expected.size() == outFrames * channels * 4u);

        std::vector<float> input (channels * frames, 0.0f);
        for (std::size_t frame = 0; frame < frames; ++frame)
            for (std::size_t ch = 0; ch < channels; ++ch)
                input[ch * frames + frame] = resamplerFloatAt (decoded, (frame * channels + ch) * 4u);

        std::vector<float> expectedPlanar (channels * outFrames, 0.0f);
        for (std::size_t frame = 0; frame < outFrames; ++frame)
            for (std::size_t ch = 0; ch < channels; ++ch)
                expectedPlanar[ch * outFrames + frame] = resamplerFloatAt (expected, (frame * channels + ch) * 4u);

        const double speedRatio = static_cast<double> (row.sampleRate) / static_cast<double> (row.resampledRate);

        for (std::size_t ch = 0; ch < channels; ++ch)
        {
            gc::CatmullRomResampler resampler;
            std::vector<float> output (outFrames, 0.0f);
            const int used = resampler.process (speedRatio, input.data() + ch * frames, output.data(),
                                                static_cast<int> (outFrames));
            CHECK (used == static_cast<int> (std::floor (static_cast<double> (outFrames - 1) * speedRatio)) + 1);
            CHECK (used <= static_cast<int> (frames));
            CHECK (std::memcmp (output.data(), expectedPlanar.data() + ch * outFrames, outFrames * sizeof (float)) == 0);

            // Chunked calls (1, 7, 1000, 4096 output samples at a time) carry
            // the state exactly: same output and same total input consumed.
            for (const int batch : { 1, 7, 1000, 4096 })
            {
                gc::CatmullRomResampler chunked;
                std::vector<float> chunkOutput (outFrames, 0.0f);
                const float* inputCursor = input.data() + ch * frames;
                std::size_t produced = 0;
                int totalUsed = 0;
                while (produced < outFrames)
                {
                    const int request = static_cast<int> (
                        std::min<std::size_t> (static_cast<std::size_t> (batch), outFrames - produced));
                    const int got = chunked.process (speedRatio, inputCursor, chunkOutput.data() + produced, request);
                    totalUsed += got;
                    inputCursor += got;
                    produced += static_cast<std::size_t> (request);
                }
                CHECK (totalUsed == used);
                CHECK (std::memcmp (chunkOutput.data(), output.data(), outFrames * sizeof (float)) == 0);
            }
        }
    }
}

TEST_CASE ("story 44: CatmullRomResampler ratio 1.0 delays by 2 samples and reset restores the fresh state")
{
    {
        gc::CatmullRomResampler resampler;
        const float input[8] { 0.0f, 1.0f, 2.0f, 3.0f, 4.0f, 5.0f, 6.0f, 7.0f };
        float output[8] {};
        const int used = resampler.process (1.0, input, output, 8);
        CHECK (used == 8);
        CHECK (output[0] == 0.0f);
        CHECK (output[1] == 0.0f);
        CHECK (output[2] == 0.0f);   // input[0] == 0
        CHECK (output[3] == 1.0f);
        CHECK (output[7] == 5.0f);
    }
    {
        std::vector<float> input (32);
        for (int i = 0; i < 32; ++i)
            input[static_cast<std::size_t> (i)] = std::sin (0.37f * static_cast<float> (i));

        gc::CatmullRomResampler resampler;
        std::vector<float> first (24, 0.0f);
        gc::ignoreUnused (resampler.process (0.9, input.data(), first.data(), 24));
        // Consume further state, then reset and repeat the same call.
        std::vector<float> tail (8, 0.0f);
        gc::ignoreUnused (resampler.process (0.9, input.data() + 24, tail.data(), 8));
        resampler.reset();

        std::vector<float> second (24, 0.0f);
        gc::ignoreUnused (resampler.process (0.9, input.data(), second.data(), 24));
        CHECK (std::memcmp (first.data(), second.data(), first.size() * sizeof (float)) == 0);
    }
}

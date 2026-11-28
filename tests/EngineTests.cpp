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
#include <cstdlib>
#include <cstring>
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
#include "engine/Transport.h"
#include "engine/VoicePool.h"
#include "io/InputLatency.h"
#include "project/ProjectController.h"
#include "TestSupport.h"

#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_cryptography/juce_cryptography.h>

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
    juce::ignoreUnused (alignment);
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
    juce::ignoreUnused (alignment);
    #ifdef _WIN32
    return _aligned_malloc (size == 0 ? 1 : size, (std::size_t) alignment);
    #else
    return std::aligned_alloc ((std::size_t) alignment, size == 0 ? 1 : size);
    #endif
}

void operator delete (void* pointer) noexcept
{
    juce::ignoreUnused (pointer);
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
        services.appData = "appdata";
        controller = std::make_unique<gc::core::project::ProjectController> (fs, services);
        engine = std::make_unique<Engine> (*controller, fs, services);
        juce::ignoreUnused (controller->create (projectName));
    }

    [[nodiscard]] juce::String writeBlob (const std::vector<char>& wavBytes)
    {
        const juce::String hashHex = juce::SHA256 (wavBytes.data(), wavBytes.size()).toHexString().toLowerCase();
        const juce::String storeDirectory = gc::core::project::ProjectController::libraryStoreDirectoryFor (services);
        REQUIRE (gc::core::project::writeAtomically (fs, juce::File (storeDirectory).getChildFile (hashHex).getFullPathName(),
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
        juce::AudioBuffer<float> buffer (2, kPullFrames);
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
    scenarioServices.appData = "appdata";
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
    gc::core::engine::SnapshotExchange exchange;

    // Reader acquires before anything was published: the default snapshot.
    CHECK (exchange.acquire().generation == 0);

    // Publish three generations; the reader must see only complete values.
    for (std::uint32_t generation = 1; generation <= 3; ++generation)
    {
        exchange.staging().generation = generation;
        exchange.staging().tempoMilliBpm = (int) (100000 + generation);
        juce::ignoreUnused (exchange.publish());
    }
    const auto& snapshot = exchange.acquire();
    CHECK (snapshot.generation == 3);
    CHECK (snapshot.tempoMilliBpm == 100003);

    // An acquire with nothing newer published keeps returning the LATEST content
    // (the regression: the reader must never recycle a stale slot).
    CHECK (exchange.acquire().generation == 3);
    CHECK (exchange.acquire().generation == 3);

    // The reader-owned slot stays stable while the writer keeps publishing.
    exchange.staging().generation = 99;
    juce::ignoreUnused (exchange.publish());
    CHECK (snapshot.generation == 3);           // the reader's slot is exclusively its own

    // Publishing again recycles: the writer's staging is a previous snapshot, and
    // the reader's next acquire sees the newest — and keeps seeing it on a re-read.
    exchange.staging().generation = 4;
    juce::ignoreUnused (exchange.publish());
    CHECK (exchange.acquire().generation == 4);
    CHECK (exchange.acquire().generation == 4);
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
    juce::AudioBuffer<float> buffer (2, 256);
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
    juce::AudioBuffer<float> buffer (2, 1);

    mixer.clear (1);
    mixer.addToStrip (0, 0, 0, 0.25f);
    mixer.addToStrip (0, 1, 0, 0.5f);
    mixer.process (buffer, snapshot, 0, 1);

    // Post-fader split: master gets the strip out AND the bus's unity return.
    CHECK (buffer.getSample (0, 0) == 0.5f);
    CHECK (buffer.getSample (1, 0) == 1.0f);

    // A send at half amount copies half; an unused bus contributes nothing.
    snapshot.strips[0].sendGain[0] = 0.5f;
    mixer.clear (1);
    mixer.addToStrip (0, 0, 0, 0.5f);
    mixer.process (buffer, snapshot, 0, 1);
    CHECK (buffer.getSample (0, 0) == 0.75f);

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

        juce::ignoreUnused (harness.engine->triggerSample (hashHex, 1, 127, -1, 0));
        const auto out = harness.pull (0);
        const float stripOut = pcm0 * centre;          // level 1000 = unity, centre pan
        CHECK (out[0] == stripOut + stripOut * sendHalf * gc::core::kSendReturnGain);
        CHECK (out[1] == stripOut + stripOut * sendHalf * gc::core::kSendReturnGain);
    }

    // Track 2: half level, hard left — gainL = 0.5 * sqrt(200/200) = 0.5, gainR = 0.
    {
        EngineHarness harness;
        const auto hashHex = harness.writeBlob (wavBytes);
        harness.addTrack (2, "Snare", 500, -100);
        REQUIRE (harness.engine->executeDocCommand (
            std::make_unique<gc::core::undo::AddAssetCommand> (gc::core::project::AssetRef { hashHex })).ok);
        harness.runEngine();

        juce::ignoreUnused (harness.engine->triggerSample (hashHex, 2, 127, -1, 0));
        const auto out = harness.pull (0);
        CHECK (out[0] == pcm0 * 0.5f);
        CHECK (out[1] == 0.0f);
    }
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
    juce::AudioBuffer<float> buffer (2, 1);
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
        juce::AudioBuffer<float> tierBuffer (2, 1);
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
    juce::AudioBuffer<float> buffer (2, 1);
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
    const juce::String storeDirectory = gc::core::project::ProjectController::libraryStoreDirectoryFor (harness.services);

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
    const juce::String storeDirectory = gc::core::project::ProjectController::libraryStoreDirectoryFor (harness.services);

    // A 24 kHz source: hydration converts to 48 kHz exactly once (patch the
    // fixture's little-endian sample-rate field; x64 and ARM64 are both LE).
    std::vector<char> halfRateBytes = makeScenarioWavBytes();
    const std::uint16_t halfRate = 24000;
    std::memcpy (halfRateBytes.data() + 24, &halfRate, sizeof (halfRate));
    const auto hashHex = juce::SHA256 (halfRateBytes.data(), halfRateBytes.size()).toHexString().toLowerCase();
    REQUIRE (gc::core::project::writeAtomically (harness.fs,
                                                 juce::File (storeDirectory).getChildFile (hashHex).getFullPathName(),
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
    juce::ignoreUnused (harness.pull (0));
    RtTelemetryFrame rt;
    REQUIRE (harness.readRt (rt));
    CHECK (rt.activeVoices == 0);

    // The engine hydrates and publishes; the voice starts at the next boundary.
    harness.runEngine();
    EngineTelemetryFrame engineFrame;
    REQUIRE (harness.readEngine (engineFrame));
    CHECK (engineFrame.poolEntriesHydrated == 1);

    juce::ignoreUnused (harness.pull (kPullFrames));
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
    const juce::String missingHash = "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa";
    REQUIRE (harness.engine->triggerSample (missingHash, 1, 90, -1, 0).ok);
    juce::ignoreUnused (harness.pull (0));                                 // no voice, hydrate request queued
    harness.runEngine();                              // hydration fails: visible refusal
    juce::ignoreUnused (harness.pull (kPullFrames));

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
    juce::ignoreUnused (harness.pull (0));

    // 93 buffers = 23808 samples: still short of the first beat. The published
    // playhead is the buffer-END derivation (stream 23808 + one buffer).
    for (int i = 0; i < 93; ++i)
        juce::ignoreUnused (harness.pull ((std::int64_t) (i + 1) * kPullFrames));
    RtTelemetryFrame rt;
    REQUIRE (harness.readRt (rt));
    CHECK (rt.playheadSamples == 23808 + kPullFrames);

    // Change the tempo to 96000 milli-BPM: the grid re-derives (beats at
    // k*30000), so beat 1 lands at transport 30000 — pull 118 covers stream
    // 29952..30208, offset 48.
    REQUIRE (harness.engine->executeDocCommand (
        std::make_unique<gc::core::undo::SetTempoCommand> (120000, 96000)).ok);
    harness.runEngine();
    juce::ignoreUnused (harness.pull (94 * kPullFrames));                  // renders with the new grid already (no beat here)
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
    auto status = harness.engine->triggerSample (juce::String ("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"), 1, 90, -1, 0);
    CHECK_FALSE (status.ok);
    CHECK (status.reason.contains ("64-digit hex"));

    // Right length, but not hex ('g').
    const auto notHex = juce::String ("gggggggggggggggggggggggggggggggggggggggggggggggggggggggggggggggg");
    status = harness.engine->triggerSample (notHex, 1, 90, -1, 0);
    CHECK_FALSE (status.ok);
    CHECK (status.reason.contains ("hex"));

    // Velocity outside the 1..127 convention.
    const auto validHash = juce::String ("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa");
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
    const auto upperHash = juce::String ("AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA");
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
    juce::ignoreUnused (out);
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
    juce::ignoreUnused (harness.pull (0));
    RtTelemetryFrame rt;
    REQUIRE (harness.readRt (rt));
    CHECK (rt.padActiveMask.test (5));           // pad PLAYING from the RT mask (its one home)
    CHECK (rt.activeVoices == 1);

    // The explicit target end-state command (AD-22) lands in the snapshot
    // mask; the RT cut is the next buffer's decision (AD-18).
    REQUIRE (harness.engine->setPadMute (5, true).ok);
    harness.runEngine();
    juce::ignoreUnused (harness.pull (kPullFrames));
    REQUIRE (harness.readRt (rt));
    CHECK_FALSE (rt.padActiveMask.test (5));
    CHECK (rt.activeVoices == 0);                // cut at the next buffer boundary

    // A hit on the muted pad is dropped BY DESIGN — no voice, no refusal stamp
    // (the mute flag itself is the visible reason).
    REQUIRE (harness.engine->triggerSample (hashHex, gc::core::kNoTrackId, gc::core::kDefaultCaptureVelocity, 5, 0).ok);
    juce::ignoreUnused (harness.pull (2 * kPullFrames));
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
    juce::ignoreUnused (harness.pull (kPullFrames));   // the boundary is kPullFrames
    REQUIRE (harness.readRt (rt));
    CHECK (rt.activeVoices == 1);
    CHECK (rt.lastTriggerDeltaSamples == 0);
    CHECK (rt.lastTriggerPadId == 0);

    // Let the one-shot ring out (24000 samples ≈ 94 buffers).
    std::int64_t stream = 2 * kPullFrames;
    for (int i = 0; i < 95; ++i)
    {
        juce::ignoreUnused (harness.pull (stream));
        stream += kPullFrames;
    }
    REQUIRE (harness.readRt (rt));
    CHECK (rt.activeVoices == 0);

    // A stale stamp: the hit still triggers (no refusal), and the staleness is
    // visible in the measured delta — UNBOUNDED by design (triage #10: the ring
    // bounds waiting, not stamp age); only the ahead-of-boundary side clamps.
    const std::int64_t staleCapture = stream - 100000;
    REQUIRE (harness.engine->triggerSample (hashHex, gc::core::kNoTrackId, gc::core::kDefaultCaptureVelocity, 0, staleCapture).ok);
    juce::ignoreUnused (harness.pull (stream));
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
    juce::ignoreUnused (harness.pull (0));
    RtTelemetryFrame rt;
    REQUIRE (harness.readRt (rt));
    CHECK (rt.lastTriggerPadId == 3);
    CHECK (rt.lastTriggerDeltaSamples == 0);

    // A hash-level hit (padId -1, the smoke legs' form) must NOT stomp it: the
    // channel keeps the last PAD hit's values until the next pad-triggered hit.
    REQUIRE (harness.engine->triggerSample (hashHex, 1, 90, -1, 0).ok);
    juce::ignoreUnused (harness.pull (kPullFrames));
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
    juce::ignoreUnused (harness.pull (0));
    REQUIRE (harness.readRt (rt));
    CHECK (rt.activeVoices == 0);
    CHECK_FALSE (rt.padActiveMask.test (3));
    CHECK (rt.lastTriggerPadId == -1);

    harness.runEngine();                               // hydrates hashA, publishes
    juce::ignoreUnused (harness.pull (kPullFrames));   // the hit resolves at this boundary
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
    juce::ignoreUnused (harness.pull (2 * kPullFrames));   // the mute cut releases the phase-1 voice
    REQUIRE (harness.readRt (rt));
    CHECK (rt.activeVoices == 0);

    REQUIRE (harness.engine->triggerSample (hashB, gc::core::kNoTrackId, gc::core::kDefaultCaptureVelocity, 3, 0).ok);
    juce::ignoreUnused (harness.pull (3 * kPullFrames));   // pending: hydration takes a round trip
    harness.runEngine();                                    // hydrate hashB, publish
    juce::ignoreUnused (harness.pull (4 * kPullFrames));   // the resolved hit meets the mute mask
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
gc::core::project::PadProgram layeredProgramForEngine (int bank, int pad, const std::vector<juce::String>& hashes)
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
    juce::ignoreUnused (harness.pull (0));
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
    juce::ignoreUnused (harness.pull (0));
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
    juce::ignoreUnused (harness.pull (0));
    RtTelemetryFrame rt;
    REQUIRE (harness.readRt (rt));
    CHECK (rt.padActiveMask.test (0));

    // Enable group 1 (an engine-state command, AD-22/AD-24): the member
    // voices cut at the next boundary — the shared fast ramp, inactive
    // within the buffer.
    REQUIRE (harness.engine->setMuteGroup (1, true).ok);
    harness.runEngine();
    juce::ignoreUnused (harness.pull (256));
    REQUIRE (harness.readRt (rt));
    CHECK_FALSE (rt.padActiveMask.test (0));
    CHECK (rt.activeVoices == 0);
    EngineTelemetryFrame engineFrame;
    REQUIRE (harness.readEngine (engineFrame));
    CHECK (engineFrame.muteGroupMask.test (1));

    // A member hit while enabled: dropped by design — no voice, no refusal
    // stamp (the mask is the visible reason).
    REQUIRE (harness.engine->triggerSample (hashHex, gc::core::kNoTrackId, 90, 0, 512).ok);
    juce::ignoreUnused (harness.pull (512));
    REQUIRE (harness.readRt (rt));
    CHECK (rt.activeVoices == 0);
    CHECK_FALSE (rt.padActiveMask.test (0));

    // Disabling never resurrects the cut voices (they are simply gone) — and
    // a NEW hit sounds again.
    REQUIRE (harness.engine->setMuteGroup (1, false).ok);
    harness.runEngine();
    juce::ignoreUnused (harness.pull (768));
    REQUIRE (harness.readRt (rt));
    CHECK (rt.activeVoices == 0);   // no resurrection
    REQUIRE (harness.engine->triggerSample (hashHex, gc::core::kNoTrackId, 90, 0, 1024).ok);
    juce::ignoreUnused (harness.pull (1024));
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
    juce::ignoreUnused (harness.pull (0));
    RtTelemetryFrame rt;
    REQUIRE (harness.readRt (rt));
    CHECK (rt.activeVoices == 32);
    CHECK (rt.maxVoicesSeen == 32);

    // The per-program ceiling: one more 4-layer hit on pad 0 needs 4 > 0 free
    // pad slots → whole-hit refusal, numberB = the pad's 32; no partial
    // layer set started.
    REQUIRE (harness.engine->triggerSample (hashHex, gc::core::kNoTrackId, 90, 0, 0).ok);
    juce::ignoreUnused (harness.pull (256));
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
    juce::ignoreUnused (harness.pull (512));
    REQUIRE (harness.readRt (rt));
    CHECK (rt.activeVoices == 64);
    // Pad 16 has no program: the plain path needs one voice and none is free.
    REQUIRE (harness.engine->triggerSample (hashHex, gc::core::kNoTrackId, 90, 16, 0).ok);
    juce::ignoreUnused (harness.pull (768));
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
    juce::ignoreUnused (harness.pull (0));
    RtTelemetryFrame rt;
    REQUIRE (harness.readRt (rt));
    CHECK (rt.activeVoices == 64);
    CHECK (rt.padActiveMask.test (16));   // the survivor is active

    // The 4-layer hit on pad 0 refuses (needs 4 > 0 free GLOBAL slots) — and
    // the refusal must NOT cut the survivor's shared choke-group voice.
    REQUIRE (harness.engine->triggerSample (hashHex, gc::core::kNoTrackId, 90, 0, 0).ok);
    juce::ignoreUnused (harness.pull (256));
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
            juce::AudioBuffer<float> buffer (2, frames);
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
        juce::ignoreUnused (pullFrames (ringBuffers));   // the voice's tail drains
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
        juce::ignoreUnused (pullFrames (4));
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
        juce::ignoreUnused (pullFrames (4));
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
    const juce::String missingHash = "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa";
    auto program = layeredProgramForEngine (0, 0, { missingHash, hashB });
    program.layers[0].bandHigh = 60;
    program.layers[1].bandLow = 61;
    REQUIRE (pushProgram (harness, program));
    harness.runEngine();

    // The hit at 50: only the body is a sounding candidate → the hit pends
    // whole; the hydration fails, naming the body's hash, and the hit drops.
    REQUIRE (harness.engine->triggerSample (missingHash, gc::core::kNoTrackId, 50, 0, 0).ok);
    juce::ignoreUnused (harness.pull (0));
    harness.runEngine();
    juce::ignoreUnused (harness.pull (256));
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
    juce::ignoreUnused (harness.pull (512));
    harness.runEngine();
    juce::ignoreUnused (harness.pull (768));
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
    juce::ignoreUnused (harness.pull (0));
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
    juce::ignoreUnused (harness.pull (256));
    REQUIRE (harness.readRt (rt));
    CHECK (rt.maxVoicesSeen == 1);
    CHECK (rt.lastTriggerPadId == 3);
    CHECK (rt.lastTriggerDeltaSamples == 256 - 100);

    // Phase 3: a program hit whose program VANISHES while waiting drops. The
    // layer names a MISSING blob, so the hit pends; the program is removed
    // BEFORE the hydration attempt; the pending hit is gone (a later hit on
    // the re-programmed pad starts exactly one voice — had the vanished
    // program's pending hit stuck, there would be two).
    const juce::String missingHash = "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb";
    auto vanishing = layeredProgramForEngine (0, 3, { missingHash });
    REQUIRE (pushProgramTransition (harness,
                                    gc::core::undo::SetPadProgramCommand::Slot { true, program },
                                    gc::core::undo::SetPadProgramCommand::Slot { true, vanishing },
                                    0, 3));
    harness.runEngine();   // publishes the program (the layer entry stays missing — the blob is absent)
    REQUIRE (harness.engine->triggerSample (missingHash, gc::core::kNoTrackId, 90, 3, 512).ok);
    juce::ignoreUnused (harness.pull (512));   // the hit pends whole
    REQUIRE (pushProgramTransition (harness,
                                    gc::core::undo::SetPadProgramCommand::Slot { true, vanishing },
                                    gc::core::undo::SetPadProgramCommand::Slot {},
                                    0, 3));
    harness.runEngine();
    juce::ignoreUnused (harness.pull (768));
    REQUIRE (harness.readRt (rt));
    CHECK (rt.activeVoices == 0);   // the pending hit dropped with its program

    // Re-program the pad with a hydratable layer: a NEW hit starts exactly
    // one voice (its max mark — the vanished program's pending hit never
    // resurrected into a second voice).
    auto revived = layeredProgramForEngine (0, 3, { hashHex });
    REQUIRE (pushProgram (harness, revived));
    harness.runEngine();
    REQUIRE (harness.engine->triggerSample (hashHex, gc::core::kNoTrackId, 90, 3, 1024).ok);
    juce::ignoreUnused (harness.pull (1024));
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
    juce::ignoreUnused (panCentre);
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
    // monotonic counter read at the handler — the result differs from "now" by
    // exactly (eventWallMs − currentWallMs), so the model's differences carry
    // the event time, not the handler time.
    const double converted = eventMsToMonotonic (500000);
    const double expectedAge = (double) 500000 - (double) juce::Time::currentTimeMillis();
    const double monotonicNow = juce::Time::getMillisecondCounterHiRes();
    // The two reads are back-to-back; allow one ms of skew between them.
    CHECK (converted >= monotonicNow + expectedAge - 1.0);
    CHECK (converted <= monotonicNow + expectedAge + 1.0);

    // Differences cancel the timebase offset: two stamps 1000 ms apart convert
    // to monotonic values 1000 ms apart (within the read skew).
    const double later = eventMsToMonotonic (501000);
    CHECK (later - converted >= 999.0);
    CHECK (later - converted <= 1001.0);
}

TEST_CASE ("a negative locate target is refused visibly and leaves the anchor unchanged")
{
    EngineHarness harness;
    harness.addTrack (1, "Kick");
    harness.runEngine();
    REQUIRE (harness.engine->transportPlay().ok);
    harness.runEngine();
    juce::ignoreUnused (harness.pull (0));
    RtTelemetryFrame rt;
    REQUIRE (harness.readRt (rt));
    CHECK (rt.playing);

    REQUIRE (harness.engine->transportLocate (-1).ok);    // the command channel accepts; the engine refuses
    harness.runEngine();
    juce::ignoreUnused (harness.pull (kPullFrames));      // the refusal relays through the rendered buffer
    REQUIRE (harness.readRt (rt));
    CHECK (rt.refusal.code == gc::core::engine::RefusalCode::commandRefused);
    CHECK (rt.refusal.stamp > 0);
    CHECK (rt.playing);                                   // the playhead was not anchored anywhere

    const auto playheadAfterRefusal = rt.playheadSamples;
    juce::ignoreUnused (harness.pull (2 * kPullFrames));  // the playhead keeps its anchored derivation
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
    juce::ignoreUnused (harness.pull (0));
    juce::ignoreUnused (harness.pull (kPullFrames));
    RtTelemetryFrame rt;
    REQUIRE (harness.readRt (rt));
    CHECK (rt.playing);
    const auto playheadAfterTwo = rt.playheadSamples;

    // The engine republishes (an unrelated dirty bit) with the SAME op sequences.
    REQUIRE (harness.engine->setMixerPreview (1, 500, 0).ok);
    harness.runEngine();
    juce::ignoreUnused (harness.pull (2 * kPullFrames));
    juce::ignoreUnused (harness.pull (3 * kPullFrames));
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
    harness.runEngine();

    // Warm everything: voices active, metronome moving, send traffic live.
    REQUIRE (harness.engine->setMetronome (true).ok);
    REQUIRE (harness.engine->transportPlay().ok);
    harness.runEngine();
    REQUIRE (harness.engine->triggerSample (hashHex, 1, 127, -1, 0).ok);
    juce::ignoreUnused (harness.pull (0));
    juce::ignoreUnused (harness.pull (kPullFrames));

    // The armed render: voices rendering, a mixer preview, transport motion.
    // The buffers and the capture vector are prepared OUTSIDE the armed region —
    // the sentinel measures the render path itself (processAudio), not the
    // pull-driver's fixture allocation.
    juce::AudioBuffer<float> armedBuffer (2, kPullFrames);
    std::vector<float> armedCapture ((std::size_t) kPullFrames * 2);

    sentinelAllocations.store (0, std::memory_order_relaxed);
    sentinelArmed.store (true, std::memory_order_relaxed);

    harness.engine->processAudio (armedBuffer, 2 * kPullFrames);
    REQUIRE (harness.engine->setMixerPreview (1, 700, 20).ok);
    harness.runEngine();                              // engine thread is NOT running: no concurrency
    harness.engine->processAudio (armedBuffer, 3 * kPullFrames);
    armedBuffer.setSample (0, 0, armedBuffer.getSample (0, 1) + armedBuffer.getSample (1, 0));
    armedCapture[0] = armedBuffer.getSample (0, 0);   // something rendered at all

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
// The cross-platform determinism golden (AD-7).
//==============================================================================

TEST_CASE ("the deterministic scenario matches the cross-platform golden hash")
{
    auto result = runDeterministicScenario (harnessServicesForScenario());
    REQUIRE (result.interleaved.size() > 0);
    MESSAGE ("deterministic scenario hash: " << juce::String::toHexString ((juce::int64) result.hash)
             << " (" << result.interleaved.size() << " samples)");
    CHECK (result.hash == kGoldenScenarioHash);
}
} // namespace

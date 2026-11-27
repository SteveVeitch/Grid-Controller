// Story 5 engine tests: the SPSC channel's order/full/empty contract, the
// triple-buffer exchange, the seqlock telemetry, the transport math and its
// single sample-position authority, the mixer formulas, the voice pool budget,
// the sample-pool lifecycle (hydration, budget refusal with the numbers,
// refcount reclaim and re-hydration), the I/O matrix rows through a pull-driver
// (processAudio called directly with prepared buffers), the allocation-sentinel
// render test, and the cross-platform determinism golden (the on-device
// engine_tests executable runs the same scenario — AD-7).

#include <doctest/doctest.h>

#include <juce_core/juce_core.h>

#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <cstring>
#include <vector>

#ifdef _WIN32
 #include <malloc.h>   // _aligned_malloc/_aligned_free for the over-aligned forms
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
// The allocation sentinel (story Implementation Notes): a counting global
// operator new guarded by an atomic flag, scoped to the render under test. It is
// defined in this TU only — while disarmed it is pass-through malloc.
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
    const std::size_t aligned = size == 0 ? 1 : size;
#ifdef _WIN32
    return _aligned_malloc (aligned, (std::size_t) alignment);
#else
    return std::aligned_alloc ((std::size_t) alignment, aligned);
#endif
}

void* operator new[] (std::size_t size, std::align_val_t alignment)
{
    if (sentinelArmed.load (std::memory_order_relaxed))
        sentinelAllocations.fetch_add (1, std::memory_order_relaxed);
    const std::size_t aligned = size == 0 ? 1 : size;
#ifdef _WIN32
    return _aligned_malloc (aligned, (std::size_t) alignment);
#else
    return std::aligned_alloc ((std::size_t) alignment, aligned);
#endif
}

void operator delete (void* pointer) noexcept { std::free (pointer); }
void operator delete[] (void* pointer) noexcept { std::free (pointer); }
void operator delete (void* pointer, std::size_t) noexcept { std::free (pointer); }
void operator delete[] (void* pointer, std::size_t) noexcept { std::free (pointer); }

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

TEST_CASE ("SPSC queue preserves order, refuses when full, pops empty")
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

TEST_CASE ("transport anchors to the stream sample position: play, stop, locate")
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

TEST_CASE ("mixer applies level, equal-power pan, sends and master sum")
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

TEST_CASE ("voice pool triggers at the budget, refuses past it, releases at voice end")
{
    gc::core::engine::SamplePool::Entry entry;
    entry.storage = std::make_unique<float[]> (64);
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

    // Velocity → gain, documented once: velocity / kMaxVelocity, linear.
    gc::core::engine::EngineSnapshot snapshot;   // stripCount 0: the (-1) strips route to master
    mixer.clear (kPullFrames);
    voices.render (mixer, snapshot, kPullFrames);
    juce::AudioBuffer<float> buffer (2, 1);
    mixer.process (buffer, snapshot, 0, 1);
    CHECK (buffer.getSample (0, 0) == 100.0f / 127.0f * entry.channelData[0][0]);

    // Rendering past the one-shot's length ends every voice and releases every
    // refcount — the budget is restored and the entry is reclaimable (AD-19).
    for (int i = 0; i < 2; ++i)
    {
        mixer.clear (kPullFrames);
        voices.render (mixer, snapshot, kPullFrames);
    }
    CHECK (voices.activeCount() == 0);
    CHECK (entry.rtRefs.load() == 0);
    CHECK (voices.trigger (&entry, 100, -1, -1));         // the budget refusal left all voices intact
}

//==============================================================================
// Story 6: the voice pool's pad ops — the mute cut and the per-buffer
// active-mask walk (AD-18/AD-24: voice lifetime is decided only on the RT side).
//==============================================================================

TEST_CASE ("voice pool: the mute cut releases the pad's voices and the active mask walks the pads")
{
    gc::core::engine::SamplePool::Entry entry;
    entry.storage = std::make_unique<float[]> (64);
    entry.channelData[0] = entry.storage.get();
    entry.channelData[1] = entry.storage.get();
    entry.lengthSamples = 64;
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

    // The cut is a per-pad decision reading the snapshot mask; the non-pad
    // voice and the other pad's voice are unaffected. Unmute never resurrects
    // a cut voice — the slot is simply free again.
    gc::core::engine::PadMask mute;
    mute.set (3);
    voices.cutPads (mute);
    CHECK (voices.activeCount() == 2);
    CHECK (entry.rtRefs.load() == 2);
    voices.buildActivePadMask (mask);
    CHECK_FALSE (mask.test (3));
    CHECK (mask.test (4));

    voices.cutPads (mute);                          // cutting again is a no-op
    CHECK (voices.activeCount() == 2);
    CHECK (entry.rtRefs.load() == 2);
}

//==============================================================================
// Sample pool.
//==============================================================================

TEST_CASE ("sample pool hydrates once, gates the budget with the numbers, reclaims at refcount zero")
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

TEST_CASE ("a trigger naming an unhydrated hash waits for hydration, then starts")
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

TEST_CASE ("a hydration failure is refused visibly, naming the hash, with no voice")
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
        REQUIRE (harness.engine->triggerSample (hashHex, gc::core::kNoTrackId, gc::core::kDefaultVelocity, pad, boundary).ok);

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

    REQUIRE (harness.engine->triggerSample (hashHex, gc::core::kNoTrackId, gc::core::kDefaultVelocity, 5, 0).ok);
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
    REQUIRE (harness.engine->triggerSample (hashHex, gc::core::kNoTrackId, gc::core::kDefaultVelocity, 5, 0).ok);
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
    REQUIRE (harness.engine->triggerSample (hashHex, gc::core::kNoTrackId, gc::core::kDefaultVelocity, 0, kPullFrames + 5000).ok);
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
    REQUIRE (harness.engine->triggerSample (hashHex, gc::core::kNoTrackId, gc::core::kDefaultVelocity, 0, staleCapture).ok);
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
    REQUIRE (harness.engine->triggerSample (hashHex, gc::core::kNoTrackId, gc::core::kDefaultVelocity, 3, 0).ok);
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

TEST_CASE ("a pad hit on an unhydrated hash waits, then starts from its ORIGINAL capture stamp; a mute set first drops the resolved hit")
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
    REQUIRE (harness.engine->triggerSample (hashA, gc::core::kNoTrackId, gc::core::kDefaultVelocity, 3, 100).ok);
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

    REQUIRE (harness.engine->triggerSample (hashB, gc::core::kNoTrackId, gc::core::kDefaultVelocity, 3, 0).ok);
    juce::ignoreUnused (harness.pull (3 * kPullFrames));   // pending: hydration takes a round trip
    harness.runEngine();                                    // hydrate hashB, publish
    juce::ignoreUnused (harness.pull (4 * kPullFrames));   // the resolved hit meets the mute mask
    REQUIRE (harness.readRt (rt));
    CHECK (rt.activeVoices == 0);
    CHECK_FALSE (rt.padActiveMask.test (3));
    CHECK (rt.lastTriggerPadId == 3);
    CHECK (rt.lastTriggerDeltaSamples == kPullFrames - 100);
}

TEST_CASE ("the note-ingress ring refuses the 257th hit visibly, naming the capacity")
{
    EngineHarness harness;
    const auto wavBytes = makeScenarioWavBytes();
    const auto hashHex = harness.writeBlob (wavBytes);

    gc::core::io::PortStatus lastStatus;
    int pushed = 0;
    for (; pushed < 257; ++pushed)
    {
        lastStatus = harness.engine->triggerSample (hashHex, gc::core::kNoTrackId, gc::core::kDefaultVelocity,
                                                    pushed % gc::core::kPadCount, 0);
        if (! lastStatus.ok)
            break;
    }
    CHECK (pushed == 256);                            // the bounded capacity (AD-3)
    CHECK_FALSE (lastStatus.ok);
    CHECK (lastStatus.reason.contains ("full"));
    CHECK (lastStatus.reason.contains ("256"));
}

TEST_CASE ("pad assignment through the doc channel routes the hit to master via the no-track sentinel")
{
    EngineHarness harness;
    const auto wavBytes = makeScenarioWavBytes();
    const auto hashHex = harness.writeBlob (wavBytes);
    harness.addTrack (1, "Kick", 0, 0);   // level 0: the strip renders silence...
    REQUIRE (harness.engine->executeDocCommand (
        std::make_unique<gc::core::undo::AddAssetCommand> (gc::core::project::AssetRef { hashHex })).ok);
    REQUIRE (harness.engine->executeDocCommand (
        std::make_unique<gc::core::undo::SetPadAssignmentCommand> (0, 0, juce::String(), hashHex)).ok);
    harness.runEngine();

    // The pad hit carries kNoTrackId: findStripIndex misses, the voice renders
    // straight to master (transitional until story 7 owns pad→track routing),
    // so the silent strip cannot mute it.
    const auto pcm0 = firstPcmSample (wavBytes);
    const float padGain = (float) gc::core::kDefaultVelocity / (float) gc::core::kMaxVelocity;   // the voice's documented linear mapping
    REQUIRE (harness.engine->triggerSample (hashHex, gc::core::kNoTrackId, gc::core::kDefaultVelocity, 0, 0).ok);
    const auto out = harness.pull (0);
    CHECK (out[0] == pcm0 * padGain);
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

TEST_CASE ("the render path performs zero allocations with voices, mixer and transport busy")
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

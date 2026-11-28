// Story 1 core tests: tone bit-determinism, FS-port round trip and visible
// failure reasons. Runs with no audio device and no platform code inside the
// core — only gc_core, the juce_core-only PlainFsAdapter, and doctest.

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest/doctest.h>

#include <juce_core/juce_core.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <numbers>
#include <vector>

#include "Constants.h"
#include "io/IFileAccessPort.h"
#include "io/PortStatus.h"
#include "io/TestToneSource.h"
#include "PlainFsAdapter.h"

namespace
{
constexpr int kFramesPerBuffer = 256;
// Enough buffers to cross the one-second phase wrap twice (96001 samples needed
// for the golden spot positions below; 376 * 256 = 96256).
constexpr int kBuffers = 376;

// Renders the tone through the real AudioClientCallback interface — planar
// buffers at successive sample positions — and returns it interleaved.
std::vector<float> renderTone (int channels, int framesPerBuffer, int numBuffers, std::int64_t startPosition = 0)
{
    gc::core::io::TestToneSource tone;
    tone.prepare (gc::core::kDefaultSampleRateHz, gc::core::kTestToneAmplitude);

    std::vector<float> out ((std::size_t) channels * framesPerBuffer * numBuffers, 0.0f);
    std::size_t offset = 0;

    for (int b = 0; b < numBuffers; ++b)
    {
        juce::AudioBuffer<float> buffer (channels, framesPerBuffer);
        tone.processAudio (buffer, startPosition + (std::int64_t) b * framesPerBuffer);

        // Frame-interleaved layout, mirroring the device buffer format.
        for (int i = 0; i < framesPerBuffer; ++i)
            for (int ch = 0; ch < channels; ++ch)
                out[offset++] = buffer.getSample (ch, i);
    }

    return out;
}
} // namespace

//==============================================================================
// Tone determinism (AD-7): the same positions must render bit-identically on
// every run, and the synthesis must match the golden formula.
//==============================================================================

TEST_CASE ("test tone is bit-identical across independent runs")
{
    const auto a = renderTone (2, kFramesPerBuffer, kBuffers);
    const auto b = renderTone (2, kFramesPerBuffer, kBuffers);

    REQUIRE (a.size() == b.size());
    CHECK (std::memcmp (a.data(), b.data(), a.size() * sizeof (float)) == 0);
}

TEST_CASE ("test tone matches the golden formula and stays within the amplitude budget")
{
    const auto out = renderTone (2, kFramesPerBuffer, kBuffers);
    const auto totalFrames = (std::int64_t) kFramesPerBuffer * kBuffers;
    REQUIRE (out.size() == (std::size_t) totalFrames * 2);

    // First sample is sin(0): exactly zero.
    CHECK (out[0] == 0.0f);

    bool withinAmplitude = true;
    for (const auto sample : out)
        if (std::abs (sample) > gc::core::kTestToneAmplitude + 1.0e-6f)
            withinAmplitude = false;
    CHECK (withinAmplitude);

    // Both channels carry the same deterministic mono tone, including positions
    // on both sides of the per-second phase wrap.
    for (std::int64_t n : { 0, 1, 137, 255, 256, 511, 47999, 48000, 48001, 96000 })
    {
        const auto index = (std::size_t) n * 2;
        REQUIRE (index + 1 < out.size());
        CHECK (out[index] == out[index + 1]);
    }

    // Spot-check absolute sample positions against the synthesis formula —
    // several of them past the 48000-sample phase wrap.
    const double rate = gc::core::kDefaultSampleRateHz;
    const double twoPi = std::numbers::pi_v<double> * 2.0;
    for (std::int64_t n : { 0, 1, 137, 255, 256, 511, 47999, 48000, 48001, 96000 })
    {
        const auto wrapped = static_cast<double> (n % (std::int64_t) rate);
        const auto expected = gc::core::kTestToneAmplitude
            * static_cast<float> (std::sin (twoPi * (gc::core::kTestToneFrequencyHz * wrapped) / rate));
        CHECK (out[(std::size_t) n * 2] == doctest::Approx (expected).epsilon (1.0e-6));
        CHECK (out[(std::size_t) n * 2 + 1] == doctest::Approx (expected).epsilon (1.0e-6));
    }
}

TEST_CASE ("tone phase and sample counter continue across a stream reopen")
{
    // One uninterrupted render, versus two sessions whose sample positions
    // continue across the boundary — exactly what the shell adapter supplies
    // when the default device changes mid-tone.
    const auto whole = renderTone (2, kFramesPerBuffer, 2);
    const auto firstSession = renderTone (2, kFramesPerBuffer, 1, 0);
    const auto secondSession = renderTone (2, kFramesPerBuffer, 1, kFramesPerBuffer);

    REQUIRE (whole.size() == firstSession.size() + secondSession.size());
    CHECK (std::memcmp (whole.data(), firstSession.data(), firstSession.size() * sizeof (float)) == 0);
    CHECK (std::memcmp (whole.data() + firstSession.size(), secondSession.data(), secondSession.size() * sizeof (float)) == 0);
}

TEST_CASE ("budget constants hold their AD-8/AD-13 relations")
{
    CHECK (gc::core::kDefaultSampleRateHz == 48000.0);
    CHECK (gc::core::kMinBufferFrames == 128);
    CHECK (gc::core::kMaxBufferFrames == 256);
    CHECK (gc::core::kMinBufferFrames < gc::core::kMaxBufferFrames);
    CHECK (gc::core::kMaxVoices == 64);
    CHECK (gc::core::kMaxVoicesPerProgram <= gc::core::kMaxVoices);
    CHECK (gc::core::kMaxTracks == 8);
    CHECK (gc::core::kMaxInsertsPerTrack == 4);
    CHECK (gc::core::kMaxMasterInserts == 2);
    CHECK (gc::core::kMaxSendBuses == 4);
    CHECK (gc::core::kSamplePoolBytes == 512u * 1024u * 1024u);

    // The test-tone constants are pinned so a typo cannot silently pass the
    // golden-formula test.
    CHECK (gc::core::kTestToneFrequencyHz == 440.0);
    CHECK (gc::core::kTestToneAmplitude == 0.2f);
}

//==============================================================================
// FS port (AD-11): a real write/read round trip through the port interface,
// plus refusals that surface visible reason strings with no exception crossing
// the boundary.
//==============================================================================

TEST_CASE ("FS port round trip: write - close - read - enumerate")
{
    gc::shell::windows::PlainFsAdapter fs;

    const auto dir = juce::File::getSpecialLocation (juce::File::tempDirectory)
                         .getChildFile ("gc-story1-fs-tests");
    const auto file = dir.getChildFile ("roundtrip.bin");
    dir.deleteRecursively();
    CHECK (dir.createDirectory().wasOk());

    juce::Random rng (0x5eed1234);
    std::vector<std::uint8_t> source (4096);
    for (auto& byte : source)
        byte = (std::uint8_t) rng.nextInt (256);

    gc::core::io::PortStatus status;
    gc::core::io::FileHandle handle = gc::core::io::kInvalidFileHandle;

    // Write.
    CHECK_NOTHROW (status = fs.open (file.getFullPathName(), gc::core::io::FileAccessMode::write, handle));
    CHECK (status.ok);
    REQUIRE (handle != gc::core::io::kInvalidFileHandle);

    CHECK_NOTHROW (status = fs.write (handle, source.data(), source.size()));
    CHECK (status.ok);

    CHECK_NOTHROW (status = fs.close (handle));
    CHECK (status.ok);

    // Read back.
    CHECK_NOTHROW (status = fs.open (file.getFullPathName(), gc::core::io::FileAccessMode::read, handle));
    CHECK (status.ok);
    REQUIRE (handle != gc::core::io::kInvalidFileHandle);

    std::vector<std::uint8_t> sink (source.size(), 0);
    std::size_t bytesRead = 0;
    CHECK_NOTHROW (status = fs.read (handle, sink.data(), sink.size(), bytesRead));
    CHECK (status.ok);
    CHECK (bytesRead == source.size());
    CHECK (std::memcmp (sink.data(), source.data(), source.size()) == 0);

    // End of file: ok with zero bytes, never an error.
    CHECK_NOTHROW (status = fs.read (handle, sink.data(), sink.size(), bytesRead));
    CHECK (status.ok);
    CHECK (bytesRead == 0);

    CHECK_NOTHROW (status = fs.close (handle));
    CHECK (status.ok);

    // Enumeration sees the file by name.
    std::vector<juce::String> names;
    CHECK_NOTHROW (status = fs.enumerate (dir.getFullPathName(), names));
    CHECK (status.ok);
    CHECK (std::find (names.begin(), names.end(), juce::String ("roundtrip.bin")) != names.end());

    dir.deleteRecursively();
}

TEST_CASE ("FS port failures surface a visible reason and no exception")
{
    gc::shell::windows::PlainFsAdapter fs;

    gc::core::io::PortStatus status;
    gc::core::io::FileHandle handle = gc::core::io::kInvalidFileHandle;
    std::size_t bytesRead = 0;
    std::vector<juce::String> names;
    std::uint8_t scratch = 0;

    const auto missing = juce::File::getSpecialLocation (juce::File::tempDirectory)
                             .getChildFile ("gc-story1-definitely-missing")
                             .getChildFile ("no-such-file.bin");

    CHECK_NOTHROW (status = fs.open (missing.getFullPathName(), gc::core::io::FileAccessMode::read, handle));
    CHECK_FALSE (status.ok);
    CHECK (status.reason.isNotEmpty());
    CHECK (status.reason.contains ("no-such-file.bin")); // the reason names the path
    CHECK (handle == gc::core::io::kInvalidFileHandle);

    CHECK_NOTHROW (status = fs.read (gc::core::io::kInvalidFileHandle, &scratch, sizeof (scratch), bytesRead));
    CHECK_FALSE (status.ok);
    CHECK (status.reason.isNotEmpty());

    CHECK_NOTHROW (status = fs.write (gc::core::io::kInvalidFileHandle, &scratch, sizeof (scratch)));
    CHECK_FALSE (status.ok);
    CHECK (status.reason.isNotEmpty());

    CHECK_NOTHROW (status = fs.close (gc::core::io::kInvalidFileHandle));
    CHECK_FALSE (status.ok);
    CHECK (status.reason.isNotEmpty());

    CHECK_NOTHROW (status = fs.enumerate (missing.getFullPathName(), names));
    CHECK_FALSE (status.ok);
    CHECK (status.reason.isNotEmpty());
    CHECK (names.empty());
}

TEST_CASE ("FS port refuses readWrite with a visible reason and no exception")
{
    gc::shell::windows::PlainFsAdapter fs;

    gc::core::io::PortStatus status;
    gc::core::io::FileHandle handle = gc::core::io::kInvalidFileHandle;

    const auto file = juce::File::getSpecialLocation (juce::File::tempDirectory)
                          .getChildFile ("gc-story1-readwrite-refusal.bin");

    CHECK_NOTHROW (status = fs.open (file.getFullPathName(), gc::core::io::FileAccessMode::readWrite, handle));
    CHECK_FALSE (status.ok);
    CHECK (status.reason.isNotEmpty());
    CHECK (handle == gc::core::io::kInvalidFileHandle);
}

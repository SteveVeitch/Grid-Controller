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
#include <filesystem>
#include <fstream>
#include <numbers>
#include <sstream>
#include <string>
#include <vector>

#if defined(_WIN32)
    #ifndef NOMINMAX
        #define NOMINMAX
    #endif
    #ifndef WIN32_LEAN_AND_MEAN
        #define WIN32_LEAN_AND_MEAN
    #endif
    #include <windows.h>
#endif

#include "Constants.h"
#include "MathOps.h"
#include "project/PatternStepOrder.h"
#include "io/CaptureRecorder.h"
#include "io/IFileAccessPort.h"
#include "io/PortStatus.h"
#include "io/TestToneSource.h"
#include "PlainFsAdapter.h"
#include "base/String.h"
#include "base/AudioBuffer.h"
#include "base/Hash.h"
#include "base/Utf8.h"
#include "ToolkitTextBridge.h"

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
        gc::AudioBuffer<float> buffer (channels, framesPerBuffer);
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
                         .getChildFile (gc::toolkitText ("gc-story1-fs-tests"));
    const auto file = dir.getChildFile (gc::toolkitText ("roundtrip.bin"));
    dir.deleteRecursively();
    CHECK (dir.createDirectory().wasOk());

    juce::Random rng (0x5eed1234);
    std::vector<std::uint8_t> source (4096);
    for (auto& byte : source)
        byte = (std::uint8_t) rng.nextInt (256);

    gc::core::io::PortStatus status;
    gc::core::io::FileHandle handle = gc::core::io::kInvalidFileHandle;

    // Write.
    CHECK_NOTHROW (status = fs.open (gc::toolkitFullPath (file), gc::core::io::FileAccessMode::write, handle));
    CHECK (status.ok);
    REQUIRE (handle != gc::core::io::kInvalidFileHandle);

    CHECK_NOTHROW (status = fs.write (handle, source.data(), source.size()));
    CHECK (status.ok);

    CHECK_NOTHROW (status = fs.close (handle));
    CHECK (status.ok);

    // Read back.
    CHECK_NOTHROW (status = fs.open (gc::toolkitFullPath (file), gc::core::io::FileAccessMode::read, handle));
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
    std::vector<gc::String> names;
    CHECK_NOTHROW (status = fs.enumerate (gc::toolkitFullPath (dir), names));
    CHECK (status.ok);
    CHECK (std::find (names.begin(), names.end(), gc::String ("roundtrip.bin")) != names.end());

    dir.deleteRecursively();
}

TEST_CASE ("FS port failures surface a visible reason and no exception")
{
    gc::shell::windows::PlainFsAdapter fs;

    gc::core::io::PortStatus status;
    gc::core::io::FileHandle handle = gc::core::io::kInvalidFileHandle;
    std::size_t bytesRead = 0;
    std::vector<gc::String> names;
    std::uint8_t scratch = 0;

    const auto missing = juce::File::getSpecialLocation (juce::File::tempDirectory)
                             .getChildFile (gc::toolkitText ("gc-story1-definitely-missing"))
                             .getChildFile (gc::toolkitText ("no-such-file.bin"));

    CHECK_NOTHROW (status = fs.open (gc::toolkitFullPath (missing), gc::core::io::FileAccessMode::read, handle));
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

    CHECK_NOTHROW (status = fs.enumerate (gc::toolkitFullPath (missing), names));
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
                          .getChildFile (gc::toolkitText ("gc-story1-readwrite-refusal.bin"));

    CHECK_NOTHROW (status = fs.open (gc::toolkitFullPath (file), gc::core::io::FileAccessMode::readWrite, handle));
    CHECK_FALSE (status.ok);
    CHECK (status.reason.isNotEmpty());
    CHECK (handle == gc::core::io::kInvalidFileHandle);
}

//==============================================================================
// Story 11 (CAP-3): the capture recorder — the ONE capture accumulator's
// headless legs (AD-3's ring discipline, the AD-8 take cap, the counted
// refusals).
//==============================================================================

TEST_CASE ("capture recorder: start refusals name their stage")
{
    gc::core::io::CaptureRecorder recorder;

    auto refused = recorder.startCapture (48000.0, 4);
    CHECK_FALSE (refused.ok);
    CHECK (refused.reason.contains ("channels"));
    refused = recorder.startCapture (0.0, 1);
    CHECK_FALSE (refused.ok);
    CHECK (refused.reason.contains ("rate"));

    // A double start (while capturing) refuses; stop/reset restore.
    REQUIRE (recorder.startCapture (48000.0, 1).ok);
    refused = recorder.startCapture (48000.0, 1);
    CHECK_FALSE (refused.ok);
    CHECK (refused.reason.contains ("already"));
    recorder.stopCapture();
    recorder.reset();
    CHECK (recorder.startCapture (48000.0, 1).ok);
    recorder.stopCapture();
    recorder.reset();
}

TEST_CASE ("capture recorder: the RT append and the non-RT drain round-trip exactly")
{
    gc::core::io::CaptureRecorder recorder;
    REQUIRE (recorder.startCapture (48000.0, 2).ok);

    // Append 5 blocks of 256 stereo frames (the RT cadence), values marked.
    constexpr int kBlocks = 5;
    std::vector<float> left ((std::size_t) 256, 0.0f);
    std::vector<float> right ((std::size_t) 256, 0.0f);
    for (int block = 0; block < kBlocks; ++block)
    {
        for (int i = 0; i < 256; ++i)
        {
            left[(std::size_t) i] = (float) (block * 256 + i) / 1280.0f;
            right[(std::size_t) i] = -left[(std::size_t) i];
        }
        const float* planar[2] = { left.data(), right.data() };
        recorder.processInput (planar, 256, block * 256);
        CHECK (recorder.drain() == 256);   // the 10 Hz cadence drains every block
    }

    CHECK (recorder.capturedFrames() == kBlocks * 256);
    CHECK (recorder.droppedFrames() == 0);
    CHECK_FALSE (recorder.capReached());

    // The store carries exactly what went in (sample-exact, both channels).
    for (int i = 0; i < kBlocks * 256; ++i)
    {
        CHECK (recorder.channelData (0)[i] == (float) i / 1280.0f);
        CHECK (recorder.channelData (1)[i] == -(float) i / 1280.0f);
    }

    // Stop keeps the PCM for the commit; reset clears it.
    recorder.stopCapture();
    CHECK (recorder.capturedFrames() == kBlocks * 256);
    recorder.reset();
    CHECK (recorder.capturedFrames() == 0);
}

TEST_CASE ("capture recorder: the ring-full refusal is counted, never silent")
{
    gc::core::io::CaptureRecorder recorder;
    REQUIRE (recorder.startCapture (48000.0, 1).ok);

    // Fill the ring (262144 frames) with no drain, then push one more block.
    std::vector<float> block ((std::size_t) 4096, 0.25f);
    const float* planar[1] = { block.data() };
    const std::size_t ring = gc::core::kCaptureRingFrames;
    std::size_t pushed = 0;
    while (pushed + 4096 <= ring)
    {
        recorder.processInput (planar, 4096, (std::int64_t) pushed);
        pushed += 4096;
    }
    CHECK (recorder.droppedFrames() == 0);
    CHECK (pushed == ring);

    // The next block does not fit: COUNTED, nothing partial enters.
    recorder.processInput (planar, 4096, (std::int64_t) pushed);
    CHECK (recorder.droppedFrames() == 4096);

    // Draining frees exactly the ring's content; a later append is accepted again.
    recorder.drain();
    CHECK (recorder.capturedFrames() == (std::int64_t) ring);
    recorder.processInput (planar, 4096, (std::int64_t) pushed);
    CHECK (recorder.droppedFrames() == 4096);   // the drop count never shrinks
    CHECK (recorder.drain() == 4096);
    recorder.reset();
}

TEST_CASE ("capture recorder: the take cap auto-stops and keeps what fit, stated with the numbers")
{
    gc::core::io::CaptureRecorder recorder;
    // The cap override exists for the tests (the header's documented injection
    // point); 1000 frames keeps the fixture tiny.
    REQUIRE (recorder.startCapture (48000.0, 1, /*capFramesOverride=*/1000).ok);
    CHECK (recorder.capFrames() == 1000);

    std::vector<float> block ((std::size_t) 600, 0.5f);
    const float* planar[1] = { block.data() };
    recorder.processInput (planar, 600, 0);
    recorder.drain();
    CHECK_FALSE (recorder.capReached());

    recorder.processInput (planar, 600, 600);   // crosses the cap
    recorder.drain();
    CHECK (recorder.capReached());
    CHECK (recorder.capturedFrames() == 1000);   // what fit
    CHECK (recorder.droppedFrames() == 200);     // the beyond-cap tail, counted

    // The sample-exact boundary: frame 1000 is exactly the cap edge.
    CHECK (recorder.channelData (0)[999] == 0.5f);

    // The seconds cap derives from the pinned constants at the default rate.
    recorder.stopCapture();
    recorder.reset();
    REQUIRE (recorder.startCapture (gc::core::kDefaultSampleRateHz, 1).ok);
    CHECK (recorder.capFrames() == (std::int64_t) gc::core::kDefaultSampleRateHz * gc::core::kMaxCaptureSeconds);
    recorder.stopCapture();
    recorder.reset();
}

TEST_CASE ("capture recorder: the drain cadence absorbs the UI tick with headroom")
{
    gc::core::io::CaptureRecorder recorder;
    REQUIRE (recorder.startCapture (48000.0, 2).ok);

    // The RT appends 256-frame blocks continuously while the non-RT side
    // drains only every 10th block (the 10 Hz tick against the RT cadence) —
    // the ring absorbs the cadence with seconds of headroom: no drops.
    std::vector<float> left ((std::size_t) 256, 0.1f);
    std::vector<float> right ((std::size_t) 256, 0.1f);
    const float* planar[2] = { left.data(), right.data() };
    for (int block = 0; block < 2000; ++block)
    {
        recorder.processInput (planar, 256, (std::int64_t) block * 256);
        if (block % 10 == 9)
            recorder.drain();
    }
    recorder.drain();

    CHECK (recorder.droppedFrames() == 0);
    CHECK (recorder.capturedFrames() == 2000 * 256);
    recorder.stopCapture();
    recorder.reset();
}

TEST_CASE ("divFloor is floor for negative and positive operands (retro A11 helper)")
{
    // The ONE floor-division helper (gc::core::divFloor, MathOps.h). Compared
    // against an independent std::floor computation over a small exact table.
    for (int n = -21; n <= 21; ++n)
    {
        for (int d : { 1, 2, 3, 4, 5, 7, 100, -1, -2, -3, -7, -100 })
        {
            const std::int64_t expected = (std::int64_t) std::floor ((double) n / (double) d);
            CHECK (gc::core::divFloor ((std::int64_t) n, (std::int64_t) d) == expected);
        }
    }
    // The non-negative domain the transport/sequencer grids use: plain division.
    CHECK (gc::core::divFloor (0, 4) == 0);
    CHECK (gc::core::divFloor (7, 4) == 1);
    CHECK (gc::core::divFloor (8, 4) == 2);
    CHECK (gc::core::divFloor (-1, 4) == -1);
    CHECK (gc::core::divFloor (-4, 4) == -1);
    CHECK (gc::core::divFloor (-5, 4) == -2);
}

TEST_CASE ("stepOrderLess is a strict weak ordering equal to the legacy comparator (retro A11 helper)")
{
    // 30 records with ties on every key component except note.
    std::vector<gc::core::project::PatternStep> steps;
    for (int i = 0; i < 30; ++i)
    {
        gc::core::project::PatternStep s;
        s.step = i % 7;
        s.bank = (i / 2) % 3;
        s.pad = (i / 3) % 5;
        s.note = (i % 4 == 0) ? -1 : (i % 12);
        steps.push_back (s);
    }
    for (const auto& a : steps)
        for (const auto& b : steps)
        {
            const bool legacy = a.step != b.step ? a.step < b.step
                              : a.bank != b.bank ? a.bank < b.bank
                              : a.pad != b.pad ? a.pad < b.pad
                              : a.note < b.note;
            CHECK (gc::core::project::stepOrderLess (a, b) == legacy);
            if (gc::core::project::stepOrderLess (a, b) && gc::core::project::stepOrderLess (b, a))
                FAIL_CHECK ("stepOrderLess is not asymmetric");
        }
    auto sorted = steps;
    gc::core::project::sortStepsCanonical (sorted);
    CHECK (std::is_sorted (sorted.begin(), sorted.end(), gc::core::project::stepOrderLess));
    CHECK (sorted.size() == steps.size());
}

//==============================================================================
// Story 44: gc::SHA256 (FIPS 180-4) and gc::isValidUtf8
//==============================================================================

namespace
{
std::string readCoreFixtureText (const char* set, const char* name)
{
    std::ifstream in ((std::filesystem::path (GC_EPIC3_FIXTURES_DIR) / set / name).string(), std::ios::binary);
    REQUIRE (in.good());
    std::ostringstream out;
    out << in.rdbuf();
    return out.str();
}

std::vector<std::uint8_t> digestFixtureInput (const std::string& name)
{
    const auto ascii = [] (const char* s)
    {
        const auto* p = reinterpret_cast<const std::uint8_t*> (s);
        return std::vector<std::uint8_t> (p, p + std::strlen (s));
    };

    if (name == "empty")
        return {};
    if (name == "abc")
        return ascii ("abc");
    if (name == "quick-brown-fox")
        return ascii ("The quick brown fox jumps over the lazy dog");
    if (name == "nist-two-block")
        return ascii ("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq");
    if (name == "nist-million-a")
        return std::vector<std::uint8_t> (1000000, static_cast<std::uint8_t> ('a'));
    if (name.rfind ("length-", 0) == 0)
    {
        const std::size_t length = static_cast<std::size_t> (std::stoi (name.substr (7)));
        std::vector<std::uint8_t> data (length);
        for (std::size_t i = 0; i < length; ++i)
            data[i] = static_cast<std::uint8_t> (i & 0xff);
        return data;
    }
    if (name == "pattern-100000")
    {
        std::vector<std::uint8_t> data (100000);
        for (std::size_t i = 0; i < data.size(); ++i)
            data[i] = static_cast<std::uint8_t> ((i * 31u + 7u) & 0xffu);
        return data;
    }
    if (name == "zeros-32")
        return std::vector<std::uint8_t> (32, 0);
    if (name == "ones-100")
        return std::vector<std::uint8_t> (100, 0xff);
    return {};
}
} // namespace

TEST_CASE ("story 44: SHA-256 matches the NIST vectors")
{
    CHECK (gc::SHA256().toHexString().toStdString()
           == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    const char* abc = "abc";
    CHECK (gc::SHA256 (abc, 3).toHexString().toStdString()
           == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    const char* fox = "The quick brown fox jumps over the lazy dog";
    CHECK (gc::SHA256 (fox, std::strlen (fox)).toHexString().toStdString()
           == "d7a8fbb307d7809469ca9abcb0082e4f8d5651e46d3cdb762d02d0bf37c9e592");
    const char* twoBlock = "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq";
    CHECK (gc::SHA256 (twoBlock, std::strlen (twoBlock)).toHexString().toStdString()
           == "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");
}

TEST_CASE ("story 44: SHA-256 reproduces every story-40 digest fixture row")
{
    const std::string text = readCoreFixtureText ("sha256", "digests.tsv");
    std::istringstream lines (text);
    std::string line;
    REQUIRE (std::getline (lines, line));   // header
    CHECK (line == "name\tbytes\tsha256");

    std::size_t rows = 0;
    while (std::getline (lines, line))
    {
        if (! line.empty() && line.back() == '\r')
            line.pop_back();
        if (line.empty())
            continue;

        const auto firstTab = line.find ('\t');
        const auto secondTab = line.find ('\t', firstTab + 1);
        REQUIRE (firstTab != std::string::npos);
        REQUIRE (secondTab != std::string::npos);

        const std::string name = line.substr (0, firstTab);
        const std::string expectedBytes = line.substr (firstTab + 1, secondTab - firstTab - 1);
        const std::string expectedHex = line.substr (secondTab + 1);

        const auto data = digestFixtureInput (name);
        INFO (name);
        CHECK (std::to_string (data.size()) == expectedBytes);
        CHECK (gc::SHA256 (data.data(), data.size()).toHexString().toStdString() == expectedHex);
        ++rows;
    }
    CHECK (rows == 18);
}

TEST_CASE ("story 44: SHA-256 streams identically to one-shot and is repeatable")
{
    {
        std::vector<std::uint8_t> data (100000);
        for (std::size_t i = 0; i < data.size(); ++i)
            data[i] = static_cast<std::uint8_t> ((i * 31u + 7u) & 0xffu);

        gc::SHA256 oneShot (data.data(), data.size());
        gc::SHA256 streamed;
        std::size_t offset = 0;
        std::size_t chunk = 13;
        while (offset < data.size())
        {
            const std::size_t take = std::min (chunk, data.size() - offset);
            streamed.update (data.data() + offset, take);
            offset += take;
            chunk = (chunk * 7 + 3) % 1000 + 1;
        }
        CHECK (streamed.toHexString() == oneShot.toHexString());
        CHECK (streamed.toHexString() == oneShot.toHexString());   // repeatable
    }
    {
        std::vector<std::uint8_t> data (1000000, static_cast<std::uint8_t> ('a'));
        gc::SHA256 streamed;
        streamed.update (nullptr, 0);
        std::size_t offset = 0;
        while (offset < data.size())
        {
            const std::size_t take = std::min<std::size_t> (65536, data.size() - offset);
            streamed.update (data.data() + offset, take);
            offset += take;
        }
        CHECK (streamed.toHexString().toStdString()
               == "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0");
    }
}

TEST_CASE ("story 44: isValidUtf8 accepts well-formed text and rejects malformed sequences")
{
    const auto accepts = [] (const char* bytes, std::size_t size)
    {
        return gc::isValidUtf8 (bytes, size);
    };

    CHECK (accepts ("", 0));
    CHECK (accepts ("plain ASCII 123", 15));
    CHECK (accepts ("caf\xc3\xa9", 5));
    CHECK (accepts ("\xe2\x82\xac", 3));
    CHECK (accepts ("\xf0\x9f\x8e\xb9", 4));
    CHECK (accepts ("\xc2\x80", 2));           // U+0080
    CHECK (accepts ("\xdf\xbf", 2));           // U+07FF
    CHECK (accepts ("\xe0\xa0\x80", 3));       // U+0800
    CHECK (accepts ("\xed\x9f\xbf", 3));       // U+D7FF
    CHECK (accepts ("\xee\x80\x80", 3));       // U+E000
    CHECK (accepts ("\xef\xbf\xbf", 3));       // U+FFFF
    CHECK (accepts ("\xf0\x90\x80\x80", 4));   // U+10000
    CHECK (accepts ("\xf4\x8f\xbf\xbf", 4));   // U+10FFFF

    CHECK_FALSE (accepts ("\x80", 1));
    CHECK_FALSE (accepts ("\xbf", 1));
    CHECK_FALSE (accepts ("\xc0\x80", 2));         // overlong NUL
    CHECK_FALSE (accepts ("\xc1\xbf", 2));         // overlong
    CHECK_FALSE (accepts ("\xe0\x80\x80", 3));     // overlong
    CHECK_FALSE (accepts ("\xe0\x9f\xbf", 3));     // overlong
    CHECK_FALSE (accepts ("\xf0\x80\x80\x80", 4)); // overlong
    CHECK_FALSE (accepts ("\xf0\x8f\xbf\xbf", 4)); // overlong
    CHECK_FALSE (accepts ("\xed\xa0\x80", 3));     // surrogate U+D800
    CHECK_FALSE (accepts ("\xed\xbf\xbf", 3));     // surrogate U+DFFF
    CHECK_FALSE (accepts ("\xf4\x90\x80\x80", 4)); // above U+10FFFF
    CHECK_FALSE (accepts ("\xf5\x80\x80\x80", 4));
    CHECK_FALSE (accepts ("\xff", 1));
    CHECK_FALSE (accepts ("\xfe", 1));
    CHECK_FALSE (accepts ("\xc2", 1));             // truncated
    CHECK_FALSE (accepts ("\xe2\x82", 2));
    CHECK_FALSE (accepts ("\xf0\x9f\x8e", 3));
    CHECK_FALSE (accepts ("ab\xc3", 3));           // stray/truncated after ASCII
    CHECK_FALSE (accepts ("\x7b\x22\x61\x22\x3a\xff\xfe\x7d", 8)); // the ProjectTests invalid bytes
}

//==============================================================================
// Story 48 (Epic 3 P4, D48-d): PlainFsAdapter's port parity after moving from
// the toolkit File API to std::filesystem + raw Win32 handles.
//==============================================================================

TEST_SUITE ("story 48 port parity")
{
namespace
{
juce::File story48Dir (const char* name)
{
    auto dir = juce::File::getSpecialLocation (juce::File::tempDirectory)
                   .getChildFile (gc::toolkitText (gc::String ("gc-story48-") + name));
    dir.deleteRecursively();
    REQUIRE (dir.createDirectory().wasOk());
    return dir;
}

void writeText (gc::shell::windows::PlainFsAdapter& fs, const gc::String& path, const char* text)
{
    gc::core::io::FileHandle handle = gc::core::io::kInvalidFileHandle;
    REQUIRE (fs.open (path, gc::core::io::FileAccessMode::write, handle).ok);
    REQUIRE (fs.write (handle, text, std::strlen (text)).ok);
    REQUIRE (fs.flush (handle).ok);
    REQUIRE (fs.close (handle).ok);
}

std::string readText (gc::shell::windows::PlainFsAdapter& fs, const gc::String& path)
{
    gc::core::io::FileHandle handle = gc::core::io::kInvalidFileHandle;
    REQUIRE (fs.open (path, gc::core::io::FileAccessMode::read, handle).ok);
    std::string text;
    char chunk[256] = {};
    for (;;)
    {
        std::size_t got = 0;
        REQUIRE (fs.read (handle, chunk, sizeof (chunk), got).ok);
        if (got == 0)
            break;
        text.append (chunk, got);
    }
    REQUIRE (fs.close (handle).ok);
    return text;
}
} // namespace

TEST_CASE ("PlainFsAdapter: enumerate skips FILE_ATTRIBUTE_HIDDEN entries")
{
    gc::shell::windows::PlainFsAdapter fs;
    const auto dir = story48Dir ("hidden");
    const gc::String visible = gc::toolkitFullPath (dir.getChildFile ("visible.bin"));
    const gc::String hidden = gc::toolkitFullPath (dir.getChildFile ("hidden.bin"));
    writeText (fs, visible, "v");
    writeText (fs, hidden, "h");

#if defined(_WIN32)
    REQUIRE (SetFileAttributesW (hidden.toWideCharPointer(), FILE_ATTRIBUTE_HIDDEN) != 0);
#endif

    std::vector<gc::String> names;
    REQUIRE (fs.enumerate (gc::toolkitFullPath (dir), names).ok);
    CHECK (std::find (names.begin(), names.end(), gc::String ("visible.bin")) != names.end());
    CHECK (std::find (names.begin(), names.end(), gc::String ("hidden.bin")) == names.end());

#if defined(_WIN32)
    SetFileAttributesW (hidden.toWideCharPointer(), FILE_ATTRIBUTE_NORMAL);
#endif
    dir.deleteRecursively();
}

TEST_CASE ("PlainFsAdapter: remove deletes an empty directory and refuses a non-empty one")
{
    gc::shell::windows::PlainFsAdapter fs;
    const auto dir = story48Dir ("remove");
    const gc::String empty = gc::toolkitFullPath (dir.getChildFile ("empty"));
    const gc::String nonempty = gc::toolkitFullPath (dir.getChildFile ("nonempty"));
    REQUIRE (juce::File (gc::toolkitText (empty)).createDirectory().wasOk());
    REQUIRE (juce::File (gc::toolkitText (nonempty)).createDirectory().wasOk());
    writeText (fs, nonempty + "/child.bin", "x");

    REQUIRE (fs.remove (empty).ok);
    bool exists = true;
    REQUIRE (fs.exists (empty, exists).ok);
    CHECK_FALSE (exists);

    const auto refused = fs.remove (nonempty);
    CHECK_FALSE (refused.ok);
    CHECK (refused.reason.contains ("could not remove"));

    dir.deleteRecursively();
}

TEST_CASE ("PlainFsAdapter: rename replaces the target; a failed rename leaves the old target intact")
{
    gc::shell::windows::PlainFsAdapter fs;
    const auto dir = story48Dir ("rename");
    const gc::String source = gc::toolkitFullPath (dir.getChildFile ("source.bin"));
    const gc::String target = gc::toolkitFullPath (dir.getChildFile ("target.bin"));
    const gc::String missing = gc::toolkitFullPath (dir.getChildFile ("missing.bin"));
    writeText (fs, target, "OLD");
    writeText (fs, source, "NEW");

    REQUIRE (fs.rename (source, target).ok);
    CHECK (readText (fs, target) == "NEW");
    bool exists = true;
    REQUIRE (fs.exists (source, exists).ok);
    CHECK_FALSE (exists);

    writeText (fs, source, "FRESH");
    const auto refused = fs.rename (missing, target);
    CHECK_FALSE (refused.ok);
    CHECK (readText (fs, target) == "NEW");

    dir.deleteRecursively();
}

TEST_CASE ("PlainFsAdapter: open in write mode replaces existing contents without appending")
{
    gc::shell::windows::PlainFsAdapter fs;
    const auto dir = story48Dir ("write-replace");
    const gc::String path = gc::toolkitFullPath (dir.getChildFile ("contents.bin"));
    writeText (fs, path, "A MUCH LONGER ORIGINAL CONTENT");
    writeText (fs, path, "AB");
    CHECK (readText (fs, path) == "AB");
    dir.deleteRecursively();
}
} // TEST_SUITE ("story 48 port parity")

#include "SafUri.h"

TEST_CASE ("story 49: SafUri factories validate their handles")
{
    using gc::shell::android::SafUri;
    using gc::shell::android::SafUriKind;

    CHECK_FALSE (SafUri().isValid());
    CHECK_FALSE (SafUri::file ("").isValid());
    CHECK_FALSE (SafUri::document ("").isValid());
    CHECK_FALSE (SafUri::tree ("").isValid());

    const auto file = SafUri::file ("/storage/emulated/0/pack.gcpat");
    CHECK (file.isValid());
    CHECK (file.kind == SafUriKind::file);
    CHECK (file.text == "/storage/emulated/0/pack.gcpat");
    CHECK (file.treeText.isEmpty());

    const auto doc = SafUri::document ("content://com.android.providers.documents/document/1");
    CHECK (doc.isValid());
    CHECK (doc.kind == SafUriKind::document);
    CHECK (doc.treeText.isEmpty());

    const auto tree = SafUri::tree ("content://com.android.providers.documents/tree/root");
    CHECK (tree.isValid());
    CHECK (tree.kind == SafUriKind::tree);
    CHECK (tree.text == "content://com.android.providers.documents/tree/root");
    CHECK (tree.treeText == tree.text);
}

TEST_CASE ("story 49: SafUri::treeChild keeps the tree handle and inherits refusal on empty child")
{
    using gc::shell::android::SafUri;
    using gc::shell::android::SafUriKind;

    const auto tree = SafUri::tree ("content://com.android.providers.documents/tree/root");
    const auto child = SafUri::treeChild (tree, "content://com.android.providers.documents/document/42");
    CHECK (child.isValid());
    CHECK (child.kind == SafUriKind::document);
    CHECK (child.text == "content://com.android.providers.documents/document/42");
    CHECK (child.treeText == tree.text);

    const auto empty = SafUri::treeChild (tree, "");
    CHECK_FALSE (empty.isValid());
    CHECK (empty.kind == SafUriKind::none);
    CHECK (empty.treeText.isEmpty());
}

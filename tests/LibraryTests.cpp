// Story 4 core tests: the single import path (AD-9) — SHA-256 over raw source
// bytes as the lowercase canonical hash, byte-identical content-addressed blob
// store with atomic writes, bounded defensive decode, idempotent re-import — the
// v2 library index with tags, search, migration and version gate (AD-26), the
// asset add/remove commands with their persisted inverse diffs (AD-10), and the
// one-shot audition source (AD-3: preallocated PCM, atomic completion, off-RT
// decode + rate conversion). The audio fixtures are tiny synthesized byte arrays
// embedded here (no audio files are committed — the repo excludes them).
//
// Runs through the real PlainFsAdapter TU and the shared failure-injecting
// harness (TestSupport.h) — no audio device, no platform code inside the core.

#include <doctest/doctest.h>

#include <juce_core/juce_core.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "Constants.h"
#include "EngineScenario.h"
#include "PlainFsAdapter.h"
#include "TestSupport.h"
#include "io/AuditionSource.h"
#include "io/IFileAccessPort.h"
#include "io/PortStatus.h"
#include "project/AtomicFile.h"
#include "project/Container.h"
#include "project/GuardedDecode.h"
#include "project/Importer.h"
#include "project/LibraryIndex.h"
#include "project/ProjectController.h"
#include "project/ProjectDoc.h"
#include "project/audio/AiffReader.h"
#include "project/audio/AudioReader.h"
#include "project/audio/Mp3Reader.h"
#include "project/audio/WavReader.h"
#include "undo/DocCommands.h"
#include "undo/UndoStack.h"
#include "base/String.h"
#include "base/StringArray.h"
#include "base/AudioBuffer.h"
#include "base/Hash.h"
#include "base/Math.h"
#include "base/Json.h"
#include "ToolkitTextBridge.h"

namespace
{
using gc::core::io::PortStatus;
using gc::core::project::ProjectDoc;
using gc::core::project::Track;

constexpr const char* kScratchPrefix = "gc-story4-";

juce::File scratchDir (const char* name)
{
    return gc::testsupport::scratchDirUnder (kScratchPrefix, name);
}

Track makeTrack (std::int64_t id, const char* name)
{
    return gc::testsupport::makeTrack (id, name);
}

//==============================================================================
// Fixture synthesis: tiny but well-formed WAV/AIFF byte arrays (16-bit PCM) and
// one minimal MPEG-1 Layer III frame pair. No audio files are committed.
//==============================================================================

void pushU32 (std::vector<char>& out, std::uint32_t value)   // little-endian
{
    for (int shift : { 0, 8, 16, 24 })
        out.push_back ((char) ((value >> shift) & 0xFFu));
}

void pushU16 (std::vector<char>& out, std::uint16_t value)   // little-endian
{
    out.push_back ((char) (value & 0xFFu));
    out.push_back ((char) ((value >> 8) & 0xFFu));
}

void pushU32Be (std::vector<char>& out, std::uint32_t value) // big-endian
{
    for (int shift : { 24, 16, 8, 0 })
        out.push_back ((char) ((value >> shift) & 0xFFu));
}

void pushU16Be (std::vector<char>& out, std::uint16_t value) // big-endian
{
    out.push_back ((char) ((value >> 8) & 0xFFu));
    out.push_back ((char) (value & 0xFFu));
}

// Interleaved 16-bit samples: a quiet ramp so every frame is non-silent.
void pushSine16 (std::vector<char>& out, int channels, int numSamples, bool bigEndian)
{
    for (int i = 0; i < numSamples; ++i)
    {
        for (int ch = 0; ch < channels; ++ch)
        {
            const auto value = (std::int16_t) ((i % 1000) * 32 - 16000 + ch); // -16000..15999+, never silence
            if (bigEndian)
                pushU16Be (out, (std::uint16_t) value);
            else
                pushU16 (out, (std::uint16_t) value);
        }
    }
}

// RIFF/WAVE PCM: canonical little-endian header + interleaved 16-bit samples.
std::vector<char> makeWavBytes (int channels, int sampleRate, int numSamples)
{
    std::vector<char> bytes;
    const std::uint32_t dataBytes = (std::uint32_t) numSamples * (std::uint32_t) channels * 2u;

    bytes.insert (bytes.end(), { 'R', 'I', 'F', 'F' });
    pushU32 (bytes, 36u + dataBytes);
    bytes.insert (bytes.end(), { 'W', 'A', 'V', 'E' });

    bytes.insert (bytes.end(), { 'f', 'm', 't', ' ' });
    pushU32 (bytes, 16u);                                          // fmt chunk payload
    pushU16 (bytes, 1u);                                           // PCM
    pushU16 (bytes, (std::uint16_t) channels);
    pushU32 (bytes, (std::uint32_t) sampleRate);
    pushU32 (bytes, (std::uint32_t) sampleRate * (std::uint32_t) channels * 2u); // byte rate
    pushU16 (bytes, (std::uint16_t) (channels * 2));               // block align
    pushU16 (bytes, 16u);                                          // bits

    bytes.insert (bytes.end(), { 'd', 'a', 't', 'a' });
    pushU32 (bytes, dataBytes);
    pushSine16 (bytes, channels, numSamples, false);
    return bytes;
}

// IEEE 754 80-bit extended float, the AIFF sample-rate encoding. The 80-bit
// format's 64-bit mantissa field is explicit-integer-bit included, so the
// normalized mantissa in [1, 2) is stored whole (bit 63 set).
void pushExtended80 (std::vector<char>& out, double value)
{
    if (value <= 0.0)
    {
        for (int i = 0; i < 10; ++i)
            out.push_back ('\0');
        return;
    }
    int exponent = 0;
    double mantissa = value;
    while (mantissa >= 2.0) { mantissa *= 0.5; ++exponent; }
    while (mantissa < 1.0)  { mantissa *= 2.0; --exponent; }

    const std::uint16_t biased = (std::uint16_t) (16383 + exponent);
    const std::uint64_t fraction = (std::uint64_t) (mantissa * 9223372036854775808.0); // mantissa * 2^63, integer bit included
    pushU16Be (out, biased);
    for (int shift : { 56, 48, 40, 32, 24, 16, 8, 0 })
        out.push_back ((char) ((fraction >> shift) & 0xFFu));
}

// FORM/AIFF: big-endian COMM + SSND chunks.
std::vector<char> makeAiffBytes (int channels, int sampleRate, int numSamples)
{
    std::vector<char> bytes;
    const std::uint32_t dataBytes = (std::uint32_t) numSamples * (std::uint32_t) channels * 2u;

    bytes.insert (bytes.end(), { 'F', 'O', 'R', 'M' });
    pushU32Be (bytes, 4u + (8u + 18u) + (8u + 8u + dataBytes));
    bytes.insert (bytes.end(), { 'A', 'I', 'F', 'F' });

    bytes.insert (bytes.end(), { 'C', 'O', 'M', 'M' });
    pushU32Be (bytes, 18u);
    pushU16Be (bytes, (std::uint16_t) channels);
    pushU32Be (bytes, (std::uint32_t) numSamples);   // frames
    pushU16Be (bytes, 16u);                          // bits
    pushExtended80 (bytes, (double) sampleRate);

    bytes.insert (bytes.end(), { 'S', 'S', 'N', 'D' });
    pushU32Be (bytes, 8u + dataBytes);
    pushU32Be (bytes, 0u);                           // offset
    pushU32Be (bytes, 0u);                           // block size
    pushSine16 (bytes, channels, numSamples, true);
    return bytes;
}

// One minimal MPEG-1 Layer III frame, mono, 44.1 kHz, 128 kbps: 0xFF 0xFB sync,
// bitrate index 9 (128 kbps), sampling index 0 (44.1 kHz), no padding, mono mode
// (0xC0). Frame length = floor (144 * 128000 / 44100) = 417 bytes; the main data
// is all zero (part2_3_length 0 → silence granules, still a valid decode).
std::vector<char> makeMp3Bytes (int frames)
{
    std::vector<char> bytes;
    for (int f = 0; f < frames; ++f)
    {
        bytes.push_back ('\xFF');
        bytes.push_back ('\xFB');
        bytes.push_back ('\x90');
        bytes.push_back ('\xC0');
        for (int i = 4; i < 417; ++i)
            bytes.push_back ('\0');
    }
    return bytes;
}

} // namespace

//==============================================================================
// AD-9: the single import path — hash, blob, metadata, registration.
//==============================================================================

TEST_CASE ("import: a well-formed WAV lands as a byte-identical blob and a lowercase metadata entry")
{
    gc::shell::windows::PlainFsAdapter fs;
    const auto dir = scratchDir ("import-wav");
    const auto store = dir.getChildFile (gc::toolkitText ("library"));
    REQUIRE (store.createDirectory().wasOk());

    const auto bytes = makeWavBytes (1, 48000, 4800);
    const auto source = dir.getChildFile (gc::toolkitText ("source.wav"));
    REQUIRE (gc::testsupport::writeFileBytes (fs, gc::toolkitFullPath (source), bytes.data(), bytes.size()));

    gc::core::project::LibraryIndex index;
    gc::core::project::Importer importer (fs, fs, gc::toolkitFullPath (store));
    gc::core::project::Importer::Result result;
    REQUIRE (importer.import (gc::toolkitFullPath (source), "kick one-shot", index, result).ok);

    // The hash is the lowercase SHA-256 over the raw source bytes, computed
    // independently here against the importer's result.
    const gc::String expectedHash = gc::SHA256 (bytes.data(), bytes.size()).toHexString();
    CHECK (result.hashHex == expectedHash);
    CHECK (result.hashHex == result.hashHex.toLowerCase());
    CHECK (result.hashHex.length() == 64);
    CHECK_FALSE (result.alreadyInStore);
    CHECK_FALSE (result.alreadyInIndex);

    // The blob is byte-identical to the source.
    const auto blobBytes = gc::testsupport::readFileBytes (fs, importer.blobPathFor (result.hashHex));
    REQUIRE (blobBytes.size() == bytes.size());
    CHECK (std::memcmp (blobBytes.data(), bytes.data(), bytes.size()) == 0);

    // One entry, hash-keyed, with the decoded metadata.
    CHECK (index.size() == 1);
    CHECK (index.lookup (result.hashHex));
    CHECK (index.nameFor (result.hashHex) == "kick one-shot");
    const auto entries = index.entries();
    REQUIRE (entries.size() == 1);
    CHECK (entries[0].hasMeta);
    CHECK (entries[0].meta.format == "wav");
    CHECK (entries[0].meta.sampleRate == 48000);
    CHECK (entries[0].meta.channels == 1);
    CHECK (entries[0].meta.bits == 16);
    CHECK (entries[0].meta.lengthSamples == 4800);

    // The v2 shape (tags + meta) survives a save/load round trip through the port.
    const auto indexFile = dir.getChildFile (gc::toolkitText ("library-index.json"));
    REQUIRE (index.save (fs, gc::toolkitFullPath (indexFile)).ok);
    gc::core::project::LibraryIndex reloaded;
    REQUIRE (reloaded.load (fs, gc::toolkitFullPath (indexFile)).ok);
    REQUIRE (reloaded.size() == 1);
    const auto reloadedEntries = reloaded.entries();
    CHECK (reloadedEntries[0] == entries[0]);

    dir.deleteRecursively();
}

TEST_CASE ("import: AIFF and MP3 sources land with their own metadata")
{
    gc::shell::windows::PlainFsAdapter fs;
    const auto dir = scratchDir ("import-formats");
    const auto store = dir.getChildFile (gc::toolkitText ("library"));
    REQUIRE (store.createDirectory().wasOk());

    gc::core::project::LibraryIndex index;
    gc::core::project::Importer importer (fs, fs, gc::toolkitFullPath (store));

    // AIFF: 44.1 kHz mono.
    const auto aiffBytes = makeAiffBytes (1, 44100, 2205);
    const auto aiffSource = dir.getChildFile (gc::toolkitText ("source.aif"));
    REQUIRE (gc::testsupport::writeFileBytes (fs, gc::toolkitFullPath (aiffSource), aiffBytes.data(), aiffBytes.size()));
    gc::core::project::Importer::Result aiffResult;
    REQUIRE (importer.import (gc::toolkitFullPath (aiffSource), "aiff one-shot", index, aiffResult).ok);
    CHECK (aiffResult.meta.format == "aiff");
    CHECK (aiffResult.meta.sampleRate == 44100);
    CHECK (aiffResult.meta.channels == 1);
    CHECK (aiffResult.meta.bits == 16);
    CHECK (aiffResult.meta.lengthSamples == 2205);

    // MP3: the embedded minimal frame pair. Pinned to the success branch — the
    // fixture decodes through JUCE's MP3 reader (verified at build time), so the
    // "import well-formed MP3" contract is asserted, not an either-branch.
    const auto mp3Bytes = makeMp3Bytes (2);
    const auto mp3Source = dir.getChildFile (gc::toolkitText ("source.mp3"));
    REQUIRE (gc::testsupport::writeFileBytes (fs, gc::toolkitFullPath (mp3Source), mp3Bytes.data(), mp3Bytes.size()));
    gc::core::project::Importer::Result mp3Result;
    REQUIRE (importer.import (gc::toolkitFullPath (mp3Source), "mp3 one-shot", index, mp3Result).ok);
    CHECK (mp3Result.meta.format == "mp3");
    CHECK (mp3Result.meta.sampleRate == 44100);   // from the frame header
    CHECK (mp3Result.meta.channels == 1);         // mono mode bit
    CHECK (mp3Result.meta.lengthSamples > 0);     // decoded frames, not a header claim

    dir.deleteRecursively();
}

TEST_CASE ("re-import through a different logical path is idempotent: one blob - one entry - name updated - tags preserved")
{
    gc::shell::windows::PlainFsAdapter fs;
    const auto dir = scratchDir ("import-idempotent");
    const auto store = dir.getChildFile (gc::toolkitText ("library"));
    REQUIRE (store.createDirectory().wasOk());

    const auto bytes = makeWavBytes (1, 48000, 960);
    const auto sourceA = dir.getChildFile (gc::toolkitText ("source-a.wav"));
    const auto sourceB = dir.getChildFile (gc::toolkitText ("renamed-and-moved.wav")); // any path, same bytes
    REQUIRE (gc::testsupport::writeFileBytes (fs, gc::toolkitFullPath (sourceA), bytes.data(), bytes.size()));
    REQUIRE (gc::testsupport::writeFileBytes (fs, gc::toolkitFullPath (sourceB), bytes.data(), bytes.size()));

    gc::core::project::LibraryIndex index;
    gc::core::project::Importer importer (fs, fs, gc::toolkitFullPath (store));
    gc::core::project::Importer::Result first;
    REQUIRE (importer.import (gc::toolkitFullPath (sourceA), "kick one-shot", index, first).ok);
    REQUIRE (index.setTags (first.hashHex, gc::StringArray { "drums", "one-shot" }).ok);

    gc::core::project::Importer::Result second;
    REQUIRE (importer.import (gc::toolkitFullPath (sourceB), "kick renamed", index, second).ok);
    CHECK (second.hashHex == first.hashHex);
    CHECK (second.alreadyInStore);
    CHECK (second.alreadyInIndex);

    // One blob, one entry; the display name updated; the tags preserved.
    std::vector<gc::String> storeNames;
    REQUIRE (fs.enumerate (gc::toolkitFullPath (store), storeNames).ok);
    CHECK (storeNames.size() == 1);
    CHECK (index.size() == 1);
    CHECK (index.nameFor (first.hashHex) == "kick renamed");
    const auto entries = index.entries();
    REQUIRE (entries.size() == 1);
    CHECK (entries[0].tags.size() == 2);
    CHECK (entries[0].tags[0] == "drums");
    CHECK (entries[0].tags[1] == "one-shot");

    dir.deleteRecursively();
}

TEST_CASE ("a malformed or corrupt source is refused visibly and leaves nothing behind")
{
    gc::shell::windows::PlainFsAdapter fs;
    const auto dir = scratchDir ("import-malformed");
    const auto store = dir.getChildFile (gc::toolkitText ("library"));
    REQUIRE (store.createDirectory().wasOk());

    gc::core::project::LibraryIndex index;
    gc::core::project::Importer importer (fs, fs, gc::toolkitFullPath (store));

    // Not audio at all: the decode stage refuses naming the path.
    const auto garbage = dir.getChildFile (gc::toolkitText ("garbage.wav"));
    const gc::String garbageText = "this is definitely not audio";
    REQUIRE (gc::testsupport::writeFileBytes (fs, gc::toolkitFullPath (garbage), garbageText.toRawUTF8(), (std::size_t) garbageText.length()));
    gc::core::project::Importer::Result garbageResult;
    auto refused = importer.import (gc::toolkitFullPath (garbage), "garbage", index, garbageResult);
    CHECK_FALSE (refused.ok);
    CHECK (refused.reason.contains ("garbage.wav"));
    CHECK (refused.reason.contains ("decode"));
    CHECK (index.size() == 0);
    CHECK (gc::testsupport::readFileBytes (fs, gc::toolkitFullPath (garbage)).size() == (std::size_t) garbageText.length()); // source untouched

    // A corrupt WAV: the container parses but the data chunk carries no samples.
    const auto empty = makeWavBytes (1, 48000, 0);
    REQUIRE (empty.size() == 44);
    const auto emptyFile = dir.getChildFile (gc::toolkitText ("empty.wav"));
    REQUIRE (gc::testsupport::writeFileBytes (fs, gc::toolkitFullPath (emptyFile), empty.data(), empty.size()));
    gc::core::project::Importer::Result emptyResult;
    refused = importer.import (gc::toolkitFullPath (emptyFile), "empty", index, emptyResult);
    CHECK_FALSE (refused.ok);
    CHECK (refused.reason.contains ("empty.wav"));
    CHECK (refused.reason.contains ("decode"));
    CHECK (index.size() == 0);

    // A truncated WAV: the header claims 4800 samples but the bytes stop partway
    // through the payload. Measured behaviour: JUCE's reader clamps the claimed
    // length to what the stream can hold (here zero) and the decode stage
    // refuses visibly — the matrix row's contract (visible refusal naming the
    // path and stage, nothing left behind). The truncation guard in the importer
    // is the backstop for containers JUCE does not clamp (see the AIFF case).
    const auto full = makeWavBytes (1, 48000, 4800);
    const auto truncated = std::vector<char> (full.begin(), full.begin() + (std::ptrdiff_t) (full.size() / 2));
    REQUIRE (truncated.size() > 44); // the header survives; the payload is cut
    const auto truncatedFile = dir.getChildFile (gc::toolkitText ("truncated.wav"));
    REQUIRE (gc::testsupport::writeFileBytes (fs, gc::toolkitFullPath (truncatedFile), truncated.data(), truncated.size()));
    gc::core::project::Importer::Result truncatedResult;
    refused = importer.import (gc::toolkitFullPath (truncatedFile), "truncated", index, truncatedResult);
    INFO (refused.reason);
    CHECK_FALSE (refused.ok);
    CHECK (refused.reason.contains ("truncated.wav"));
    CHECK (refused.reason.contains ("decode"));
    CHECK (index.size() == 0);

    // No blob at all in the store after any of the refusals.
    std::vector<gc::String> storeNames;
    REQUIRE (fs.enumerate (gc::toolkitFullPath (store), storeNames).ok);
    CHECK (storeNames.empty());

    dir.deleteRecursively();
}

TEST_CASE ("oversize sources are refused with the numbers - no partial write")
{
    gc::shell::windows::PlainFsAdapter fs;
    const auto dir = scratchDir ("import-oversize");
    const auto store = dir.getChildFile (gc::toolkitText ("library"));
    REQUIRE (store.createDirectory().wasOk());

    gc::core::project::LibraryIndex index;

    // Byte budget: a tiny injected cap (the real one is the Constants budget).
    // The chunked reader walks the source through the port with no size method,
    // so the refusal names the budget and the bytes it walked before refusing.
    const std::vector<char> smallBytes = makeWavBytes (1, 48000, 4800);
    const auto source = dir.getChildFile (gc::toolkitText ("source.wav"));
    REQUIRE (gc::testsupport::writeFileBytes (fs, gc::toolkitFullPath (source), smallBytes.data(), smallBytes.size()));

    gc::core::project::Importer byteCapped (fs, fs, gc::toolkitFullPath (store), 16, gc::core::kMaxDecodedSamples);
    gc::core::project::Importer::Result result;
    auto refused = byteCapped.import (gc::toolkitFullPath (source), "too big", index, result);
    CHECK_FALSE (refused.ok);
    CHECK (refused.reason.contains ("source.wav"));
    CHECK (refused.reason.contains ("16-byte import budget"));
    CHECK (index.size() == 0);
    CHECK_FALSE (gc::testsupport::fileExists (fs, byteCapped.blobPathFor ("0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef")));

    // Decode budget: the file imports fine as bytes but decodes to more
    // samples than the injected cap allows.
    gc::core::project::Importer decodeCapped (fs, fs, gc::toolkitFullPath (store), gc::core::kMaxImportBytes, 10);
    refused = decodeCapped.import (gc::toolkitFullPath (source), "too long", index, result);
    CHECK_FALSE (refused.ok);
    CHECK (refused.reason.contains (gc::String (4800)));
    CHECK (refused.reason.contains (gc::String (10)));
    CHECK (index.size() == 0);

    std::vector<gc::String> storeNames;
    REQUIRE (fs.enumerate (gc::toolkitFullPath (store), storeNames).ok);
    CHECK (storeNames.empty()); // no partial blob anywhere

    dir.deleteRecursively();
}

TEST_CASE ("an injected source-read or store-write failure leaves no partial blob and the index unchanged")
{
    gc::shell::windows::PlainFsAdapter realFs;
    const auto dir = scratchDir ("import-failure");
    const auto store = dir.getChildFile (gc::toolkitText ("library"));
    REQUIRE (store.createDirectory().wasOk());

    const auto bytes = makeWavBytes (1, 48000, 960);
    const auto source = dir.getChildFile (gc::toolkitText ("source.wav"));
    REQUIRE (gc::testsupport::writeFileBytes (realFs, gc::toolkitFullPath (source), bytes.data(), bytes.size()));

    gc::core::project::LibraryIndex index;
    gc::testsupport::InjectingFs fs (realFs);
    gc::core::project::Importer importer (fs, fs, gc::toolkitFullPath (store));
    gc::core::project::Importer::Result result;

    // Source read failure: the refusal names the path and the read; no blob.
    fs.failRead = true;
    auto refused = importer.import (gc::toolkitFullPath (source), "kick", index, result);
    CHECK_FALSE (refused.ok);
    CHECK (refused.reason.contains ("source.wav"));
    CHECK (refused.reason.contains ("read"));
    CHECK (index.size() == 0);
    fs.failRead = false;

    // Store write failure: the refusal names the operation; the temp is cleaned,
    // the blob is absent and the index is unchanged.
    fs.failWrite = true;
    refused = importer.import (gc::toolkitFullPath (source), "kick", index, result);
    CHECK_FALSE (refused.ok);
    CHECK (refused.reason.contains ("source.wav"));
    CHECK (refused.reason.contains ("write"));
    CHECK (index.size() == 0);
    std::vector<gc::String> storeNames;
    REQUIRE (realFs.enumerate (gc::toolkitFullPath (store), storeNames).ok);
    CHECK (storeNames.empty()); // no partial blob, no surviving temp
    fs.failWrite = false;

    // Without injection the same import lands cleanly.
    REQUIRE (importer.import (gc::toolkitFullPath (source), "kick", index, result).ok);
    CHECK (index.size() == 1);

    dir.deleteRecursively();
}

//==============================================================================
// AD-26: the v2 index — migration, version gate, tags, search.
//==============================================================================

TEST_CASE ("a truncated AIFF is refused visibly: the truncation guard fires where the reader does not clamp")
{
    gc::shell::windows::PlainFsAdapter fs;
    const auto dir = scratchDir ("import-truncated-aiff");
    const auto store = dir.getChildFile (gc::toolkitText ("library"));
    REQUIRE (store.createDirectory().wasOk());

    gc::core::project::LibraryIndex index;
    gc::core::project::Importer importer (fs, fs, gc::toolkitFullPath (store));

    // COMM claims 2205 frames but the SSND payload is cut in half.
    const auto fullAiff = makeAiffBytes (1, 44100, 2205);
    const auto truncatedAiff = std::vector<char> (fullAiff.begin(), fullAiff.begin() + (std::ptrdiff_t) (fullAiff.size() / 2));
    REQUIRE (truncatedAiff.size() > 54); // the FORM/COMM/SSND headers survive; the payload is cut
    const auto source = dir.getChildFile (gc::toolkitText ("truncated.aif"));
    REQUIRE (gc::testsupport::writeFileBytes (fs, gc::toolkitFullPath (source), truncatedAiff.data(), truncatedAiff.size()));

    gc::core::project::Importer::Result result;
    auto refused = importer.import (gc::toolkitFullPath (source), "truncated aiff", index, result);
    INFO (refused.reason);
    CHECK_FALSE (refused.ok);
    CHECK (refused.reason.contains ("truncated.aif"));
    CHECK (refused.reason.contains ("truncated"));
    CHECK (refused.reason.contains ("4410 payload bytes"));
    CHECK (index.size() == 0);
    std::vector<gc::String> storeNames;
    REQUIRE (fs.enumerate (gc::toolkitFullPath (store), storeNames).ok);
    CHECK (storeNames.empty()); // no blob, no surviving temp

    dir.deleteRecursively();
}

TEST_CASE ("a v1 index migrates to v3 in place; an unknown newer version refuses visibly")
{
    gc::shell::windows::PlainFsAdapter fs;
    const auto dir = scratchDir ("index-migration");
    const auto indexFile = dir.getChildFile (gc::toolkitText ("library-index.json"));

    // A story-3 v1 file: entries carry hash+name only.
    const auto v1 = R"({ "format_version": 1, "entries": [ { "hash": ")"
                  + gc::String::repeatedString ("a", 64) + R"(", "name": "kick one-shot" } ] })";
    REQUIRE (gc::core::project::writeAtomically (fs, gc::toolkitFullPath (indexFile), v1).ok);

    gc::core::project::LibraryIndex index;
    REQUIRE (index.load (fs, gc::toolkitFullPath (indexFile)).ok);
    CHECK (index.size() == 1);
    CHECK (index.lookup (gc::String::repeatedString ("a", 64)));
    CHECK (index.nameFor (gc::String::repeatedString ("a", 64)) == "kick one-shot");

    // Migration: entries kept, tags empty, metadata defaulted, origin the
    // v3 default ("import" — the recorded-source marking did not exist yet).
    const auto entries = index.entries();
    REQUIRE (entries.size() == 1);
    CHECK (entries[0].tags.isEmpty());
    CHECK_FALSE (entries[0].hasMeta);
    CHECK (entries[0].meta.format.isEmpty());
    CHECK (entries[0].meta.sampleRate == 0);
    CHECK (entries[0].meta.lengthSamples == 0);
    CHECK (entries[0].origin == "import");

    // The migrated index saves as v3 (tags present, no meta key — the omitted
    // key is what keeps the migration marker alive; the origin marks every
    // entry) and reloads.
    REQUIRE (index.save (fs, gc::toolkitFullPath (indexFile)).ok);
    const auto savedBytes = gc::testsupport::readFileBytes (fs, gc::toolkitFullPath (indexFile));
    const auto text = gc::String::fromUTF8 (savedBytes.data(), (int) savedBytes.size());
    const auto parsed = gc::Json::parse (text);
    CHECK ((int) parsed.getProperty ("format_version", gc::var (0)) == 3);
    CHECK (text.contains ("\"tags\""));
    CHECK_FALSE (text.contains ("\"meta\""));
    CHECK (text.contains ("\"origin\""));
    gc::core::project::LibraryIndex reloaded;
    REQUIRE (reloaded.load (fs, gc::toolkitFullPath (indexFile)).ok);
    CHECK (reloaded.size() == 1);
    const auto reloadedEntries = reloaded.entries();
    REQUIRE (reloadedEntries.size() == 1);
    CHECK_FALSE (reloadedEntries[0].hasMeta);   // the migration marker survives the round trip
    CHECK (reloadedEntries[0].tags.isEmpty());
    CHECK (reloadedEntries[0].meta.sampleRate == 0);
    CHECK (reloadedEntries[0].origin == "import");

    // An unknown newer version refuses visibly, naming found vs supported.
    const auto newer = R"({ "format_version": 4, "entries": [] })";
    REQUIRE (gc::core::project::writeAtomically (fs, gc::toolkitFullPath (indexFile), newer).ok);
    gc::core::project::LibraryIndex refused;
    auto status = refused.load (fs, gc::toolkitFullPath (indexFile));
    CHECK_FALSE (status.ok);
    CHECK (status.reason.contains ("4"));
    CHECK (status.reason.contains ("supported"));

    dir.deleteRecursively();
}

TEST_CASE ("tags and search: set - remove - case-insensitive queries - visible refusals")
{
    gc::core::project::LibraryIndex index;
    const auto hashA = gc::String::repeatedString ("a", 64);
    const auto hashB = gc::String::repeatedString ("b", 64);
    REQUIRE (index.registerHash (hashA, "kick one-shot").ok);
    REQUIRE (index.registerHash (hashB, "snare one-shot").ok);

    // Tag identity is case-insensitive and trimmed; the first spelling wins.
    REQUIRE (index.setTags (hashA, gc::StringArray { "Drums", " drums ", "Mono", "" }).ok);
    const auto tagged = index.entries();
    REQUIRE (tagged.size() == 2);
    CHECK (tagged[0].tags.size() == 2);
    CHECK (tagged[0].tags[0] == "Drums");
    CHECK (tagged[0].tags[1] == "Mono");

    // Search by name substring (case-insensitive) and by tag.
    CHECK (index.search ("kick", "").size() == 1);
    CHECK (index.search ("KICK", "").size() == 1);
    CHECK (index.search ("one-shot", "").size() == 2);
    CHECK (index.search ("", "mono").size() == 1);
    CHECK (index.search ("", "MONO").size() == 1);
    CHECK (index.search ("", "drums").size() == 1);
    CHECK (index.search ("snare", "drums").size() == 0);   // name + tag must both hold
    CHECK (index.search ("kick", "drums").size() == 1);
    CHECK (index.search ("nope", "").empty());

    // Un-tagging is case-insensitive; an unknown hash refuses visibly.
    REQUIRE (index.removeTag (hashA, "DRUMS").ok);
    CHECK (index.search ("", "drums").empty());
    CHECK (index.nameFor (hashA) == "kick one-shot"); // untagging keeps the entry

    auto refused = index.setTags (gc::String::repeatedString ("c", 64), { "x" });
    CHECK_FALSE (refused.ok);
    CHECK (refused.reason.contains ("no entry with that hash"));
    refused = index.removeTag (gc::String::repeatedString ("d", 64), "x");
    CHECK_FALSE (refused.ok);
    CHECK (refused.reason.contains ("no entry with that hash"));
}

//==============================================================================
// AD-3: the one-shot audition source — preallocated PCM, atomic completion,
// one-time off-RT rate conversion.
//==============================================================================

TEST_CASE ("audition: a missing blob refuses visibly and nothing plays")
{
    gc::shell::windows::PlainFsAdapter fs;
    const auto dir = scratchDir ("audition-missing");

    gc::core::io::AuditionSource source;
    auto refused = source.load (fs, gc::toolkitFullPath (dir.getChildFile (gc::toolkitText ("no-such-blob"))), 48000.0);
    CHECK_FALSE (refused.ok);
    CHECK (refused.reason.contains ("no-such-blob"));
    CHECK_FALSE (source.isPlaying());
    CHECK_FALSE (source.isFinished());

    // Nothing plays: the callback outputs silence.
    gc::AudioBuffer<float> buffer (2, 256);
    source.processAudio (buffer, 0);
    CHECK (buffer.getMagnitude (0, 0, 256) == 0.0f);
    CHECK (buffer.getMagnitude (1, 0, 256) == 0.0f);

    dir.deleteRecursively();
}

TEST_CASE ("audition: plays preallocated PCM to completion - mono into both channels - stops cleanly")
{
    gc::shell::windows::PlainFsAdapter fs;
    const auto dir = scratchDir ("audition-play");

    const auto bytes = makeWavBytes (1, 48000, 4800);
    const auto blob = dir.getChildFile (gc::toolkitText ("blob"));
    REQUIRE (gc::core::project::writeAtomically (fs, gc::toolkitFullPath (blob), bytes.data(), bytes.size()).ok);

    gc::core::io::AuditionSource source;
    REQUIRE (source.load (fs, gc::toolkitFullPath (blob), 48000.0).ok);
    CHECK (source.isPlaying());
    CHECK_FALSE (source.isFinished());

    // The first frames are non-silent and the mono blob plays into both channels.
    gc::AudioBuffer<float> buffer (2, 256);
    source.processAudio (buffer, 0);
    const float left = buffer.getMagnitude (0, 0, 256);
    const float right = buffer.getMagnitude (1, 0, 256);
    CHECK (left > 0.0f);
    CHECK (left == right);

    // Exactly 4800 frames to completion (the pre-loop probe already consumed
    // one 256-frame buffer); the source stops via the atomic flag.
    int frames = 256;
    bool finished = false;
    while (frames < 4800 * 4)
    {
        source.processAudio (buffer, frames);
        frames += buffer.getNumSamples();
        if (source.isFinished())
        {
            finished = true;
            break;
        }
    }
    CHECK (finished);
    CHECK_FALSE (source.isPlaying());
    CHECK (frames >= 4800);                     // played through the whole blob
    CHECK (frames < 4800 + buffer.getNumSamples()); // and not a frame more than one buffer past it

    // After completion the callback is silent.
    buffer.clear();
    source.processAudio (buffer, frames);
    CHECK (buffer.getMagnitude (0, 0, buffer.getNumSamples()) == 0.0f);

    dir.deleteRecursively();
}

TEST_CASE ("audition: one-time linear rate conversion when the decoded rate differs")
{
    gc::shell::windows::PlainFsAdapter fs;
    const auto dir = scratchDir ("audition-rate");

    // A 24 kHz blob auditioned through a 48 kHz stream: the linear conversion
    // doubles the frame count, once, off-RT.
    const auto bytes = makeWavBytes (1, 24000, 2400);
    const auto blob = dir.getChildFile (gc::toolkitText ("blob-24k"));
    REQUIRE (gc::core::project::writeAtomically (fs, gc::toolkitFullPath (blob), bytes.data(), bytes.size()).ok);

    gc::core::io::AuditionSource source;
    REQUIRE (source.load (fs, gc::toolkitFullPath (blob), 48000.0).ok);

    int frames = 0;
    bool finished = false;
    gc::AudioBuffer<float> buffer (1, 256);
    while (frames < 2400 * 8)
    {
        source.processAudio (buffer, frames);
        frames += buffer.getNumSamples();
        if (source.isFinished())
        {
            finished = true;
            break;
        }
    }
    CHECK (finished);
    CHECK (frames >= 4800); // 2400 source frames doubled by the 24k -> 48k conversion
    CHECK (frames < 4800 + 256);

    dir.deleteRecursively();
}

// Regression: audition's chunked decode used to write every 4096-frame chunk
// at the PCM buffer's index 0, leaving the tail uninitialised. A long ramp
// must be non-silent and finite even in its last 1024 frames.
TEST_CASE ("audition: a >4096-frame source decodes the tail (chunk-offset regression)")
{
    gc::shell::windows::PlainFsAdapter fs;
    const auto dir = scratchDir ("audition-chunked");

    // 10000 frames at 44.1 kHz spans three 4096-frame chunks; no rate
    // conversion (the blob rate equals the stream rate) so the expected PCM
    // ramp is known exactly.
    const auto bytes = makeWavBytes (2, 44100, 10000);
    const auto blob = dir.getChildFile (gc::toolkitText ("blob-long"));
    REQUIRE (gc::core::project::writeAtomically (fs, gc::toolkitFullPath (blob), bytes.data(), bytes.size()).ok);

    gc::core::io::AuditionSource source;
    REQUIRE (source.load (fs, gc::toolkitFullPath (blob), 44100.0).ok);
    CHECK (source.isPlaying());

    gc::AudioBuffer<float> buffer (2, 256);
    std::vector<float> leftPcm;
    leftPcm.reserve (10000);
    int frames = 0;
    while (frames < 10000 && ! source.isFinished())
    {
        source.processAudio (buffer, frames);
        const int take = std::min (buffer.getNumSamples(), 10000 - frames);
        for (int i = 0; i < take; ++i)
            leftPcm.push_back (buffer.getSample (0, i));
        frames += take;
    }
    REQUIRE ((int) leftPcm.size() == 10000);
    CHECK (source.isFinished());

    // The tail (last 1024 frames) must carry the same ramp signal as the head,
    // not uninitialised memory. The fixture's sample n is ((n % 1000) * 32
    // - 16000) / 32768; with the 90-degree offset on odd (right-channel)
    // interleaved samples the left channel's value at frame n is the same
    // formula applied to n.
    double headRms = 0.0, tailRms = 0.0;
    for (int i = 0; i < 1024; ++i)
    {
        const float head = leftPcm[(std::size_t) i];
        const float tail = leftPcm[(std::size_t) (10000 - 1024 + i)];
        CHECK (std::isfinite (head));
        CHECK (std::isfinite (tail));
        headRms += (double) head * (double) head;
        tailRms += (double) tail * (double) tail;
    }
    headRms = std::sqrt (headRms / 1024.0);
    tailRms = std::sqrt (tailRms / 1024.0);
    CHECK (headRms > 0.2);
    CHECK (tailRms > 0.2);          // fails on the old uninitialised tail
    CHECK (tailRms > headRms * 0.5);
    CHECK (tailRms < headRms * 2.0);

    dir.deleteRecursively();
}

TEST_CASE ("audition: one voice — a second load while playing refuses - stop then load restarts")
{
    gc::shell::windows::PlainFsAdapter fs;
    const auto dir = scratchDir ("audition-restart");

    const auto bytesA = makeWavBytes (1, 48000, 96000); // long enough to outlive the test loop
    const auto blobA = dir.getChildFile (gc::toolkitText ("blob-a"));
    REQUIRE (gc::core::project::writeAtomically (fs, gc::toolkitFullPath (blobA), bytesA.data(), bytesA.size()).ok);
    const auto bytesB = makeWavBytes (2, 48000, 480);
    const auto blobB = dir.getChildFile (gc::toolkitText ("blob-b"));
    REQUIRE (gc::core::project::writeAtomically (fs, gc::toolkitFullPath (blobB), bytesB.data(), bytesB.size()).ok);

    gc::core::io::AuditionSource source;
    REQUIRE (source.load (fs, gc::toolkitFullPath (blobA), 48000.0).ok);
    CHECK (source.isPlaying());

    // The new request must not race the playing one: refuse visibly.
    auto refused = source.load (fs, gc::toolkitFullPath (blobB), 48000.0);
    CHECK_FALSE (refused.ok);
    CHECK (refused.reason.contains ("still playing"));
    CHECK (source.isPlaying());

    // The shell stops (closes its stream) then loads: previous stops, new starts.
    source.stop();
    CHECK_FALSE (source.isPlaying());
    REQUIRE (source.load (fs, gc::toolkitFullPath (blobB), 48000.0).ok);
    CHECK (source.isPlaying());
    CHECK_FALSE (source.isFinished());

    // The new audition completes at ITS length (the restart is deterministic).
    int frames = 0;
    while (frames < 96000 * 2 && ! source.isFinished())
    {
        gc::AudioBuffer<float> buffer (2, 256);
        source.processAudio (buffer, frames);
        frames += 256;
    }
    CHECK (source.isFinished());
    CHECK (frames >= 480);
    CHECK (frames < 480 + 256);

    dir.deleteRecursively();
}

//==============================================================================
// AD-10: the asset add/remove command pair and the persisted-history factory.
//==============================================================================

TEST_CASE ("asset commands: inverse diffs - duplicate-add and remove-missing refused visibly")
{
    const auto hash = gc::String::repeatedString ("e", 64);

    ProjectDoc doc;
    gc::core::undo::UndoStack stack (doc);

    REQUIRE (stack.push (std::make_unique<gc::core::undo::AddAssetCommand> (gc::core::project::AssetRef { hash })).ok);
    CHECK (doc.assets.size() == 1);
    CHECK (doc.assets[0].hashHex == hash);

    // Duplicate add: refused visibly, doc untouched.
    auto refused = stack.push (std::make_unique<gc::core::undo::AddAssetCommand> (gc::core::project::AssetRef { hash }));
    CHECK_FALSE (refused.ok);
    CHECK (refused.reason.contains ("already exists"));
    CHECK (doc.assets.size() == 1);

    // An uppercase case variant is the same asset (AD-9: lowercase canonical):
    // the command boundary canonicalizes, so the duplicate-add refusal holds.
    refused = stack.push (std::make_unique<gc::core::undo::AddAssetCommand> (
                 gc::core::project::AssetRef { gc::String::repeatedString ("E", 64) }));
    CHECK_FALSE (refused.ok);
    CHECK (refused.reason.contains ("already exists"));
    CHECK (doc.assets.size() == 1);
    CHECK (doc.assets[0].hashHex == hash); // the stored form stays lowercase

    // Remove of a missing hash: refused visibly.
    refused = stack.push (std::make_unique<gc::core::undo::RemoveAssetCommand> (gc::core::project::AssetRef { gc::String::repeatedString ("f", 64) }));
    CHECK_FALSE (refused.ok);
    CHECK (refused.reason.contains ("no asset with hash"));
    CHECK (doc.assets.size() == 1);

    // The pair is the exact inverse: undo removes, redo restores.
    REQUIRE (stack.undo().ok);
    CHECK (doc.assets.empty());
    REQUIRE (stack.redo().ok);
    CHECK (doc.assets.size() == 1);
    CHECK (doc.assets[0].hashHex == hash);
}

TEST_CASE ("asset command records round trip through the persisted-history factory")
{
    const auto hash = gc::String::repeatedString ("9", 64);

    // addAsset: forward adds, inverse removes.
    gc::core::undo::CommandPair addPair;
    gc::String reason;
    gc::core::project::AssetRef asset { hash };
    REQUIRE (gc::core::undo::makeCommandPairFromRecord ("addAsset", gc::core::project::assetToVar (asset), addPair, reason));
    ProjectDoc doc;
    CHECK (addPair.forward->apply (doc, reason) != nullptr);
    CHECK (doc.assets.size() == 1);
    CHECK (addPair.inverse->apply (doc, reason) != nullptr);
    CHECK (doc.assets.empty());

    // removeAsset: the swapped pair.
    gc::core::undo::CommandPair removePair;
    REQUIRE (gc::core::undo::makeCommandPairFromRecord ("removeAsset", gc::core::project::assetToVar (asset), removePair, reason));
    doc.assets.push_back (asset);
    CHECK (removePair.forward->apply (doc, reason) != nullptr);
    CHECK (doc.assets.empty());

    // A malformed (non-hex) record refuses visibly.
    gc::core::undo::CommandPair badPair;
    auto* badObject = new gc::DynamicObject();
    badObject->setProperty ("hash", "not-a-hash");
    CHECK_FALSE (gc::core::undo::makeCommandPairFromRecord ("addAsset", gc::var (badObject), badPair, reason));
    CHECK (reason.contains ("non-hex"));

    // A restored history rebuilds the asset ops and they stay live. The doc
    // handed to the restored stack must be the post-command state (exactly what
    // the container loads: doc + history are one consistent state).
    ProjectDoc doc2;
    gc::core::undo::UndoStack stack (doc2);
    REQUIRE (stack.push (std::make_unique<gc::core::undo::AddAssetCommand> (asset)).ok);
    REQUIRE (stack.push (std::make_unique<gc::core::undo::SetTempoCommand> (120000, 132000)).ok);

    ProjectDoc loadedDoc = doc2;
    gc::core::undo::UndoStack restored (loadedDoc);
    REQUIRE (restored.restoreHistory (stack.historyToVar(), reason).ok);
    CHECK (restored.depth() == 2);
    REQUIRE (restored.undo().ok);   // the tempo undoes...
    CHECK (loadedDoc.tempoMilliBpm == 120000);
    REQUIRE (restored.undo().ok);   // ...then the asset op (rebuilt by the factory)
    CHECK (loadedDoc.assets.empty());
    REQUIRE (restored.redo().ok);
    CHECK (loadedDoc.assets.size() == 1);
    CHECK (loadedDoc.assets[0].hashHex == hash);
}

TEST_CASE ("hostile containers: channel counts and truncation are refused with the numbers - both decode paths")
{
    gc::shell::windows::PlainFsAdapter fs;
    const auto dir = scratchDir ("import-hostile");
    const auto store = dir.getChildFile (gc::toolkitText ("library"));
    REQUIRE (store.createDirectory().wasOk());

    gc::core::project::LibraryIndex index;
    gc::core::project::Importer importer (fs, fs, gc::toolkitFullPath (store));

    // The app is mono/stereo end to end: 3 channels is refused naming the count.
    const auto threeChannels = makeWavBytes (3, 48000, 480);
    const auto hostile = dir.getChildFile (gc::toolkitText ("three-channel.wav"));
    REQUIRE (gc::testsupport::writeFileBytes (fs, gc::toolkitFullPath (hostile), threeChannels.data(), threeChannels.size()));
    gc::core::project::Importer::Result result;
    auto refused = importer.import (gc::toolkitFullPath (hostile), "too many channels", index, result);
    CHECK_FALSE (refused.ok);
    CHECK (refused.reason.contains ("three-channel.wav"));
    CHECK (refused.reason.contains (gc::String (3)));
    CHECK (refused.reason.contains (gc::String (gc::core::kMaxImportChannels)));
    CHECK (index.size() == 0);

    // Stereo is still inside the budget.
    const auto stereo = makeWavBytes (2, 48000, 480);
    const auto stereoFile = dir.getChildFile (gc::toolkitText ("stereo.wav"));
    REQUIRE (gc::testsupport::writeFileBytes (fs, gc::toolkitFullPath (stereoFile), stereo.data(), stereo.size()));
    REQUIRE (importer.import (gc::toolkitFullPath (stereoFile), "stereo", index, result).ok);
    CHECK (result.meta.channels == 2);

    // A truncated AIFF container: COMM claims 4800 frames (the AIFF reader
    // derives its length from COMM, not the file tail), but the SSND payload
    // actually present carries 100 samples — the truncation guard compares the
    // claimed payload against the real bytes. (A WAV with an overrunning data
    // chunk is refused even earlier: its reader reports length 0.)
    auto truncated = makeAiffBytes (1, 48000, 4800);
    truncated.resize (54 + 100 * 2);
    const auto truncatedFile = dir.getChildFile (gc::toolkitText ("cut-short.aif"));
    REQUIRE (gc::testsupport::writeFileBytes (fs, gc::toolkitFullPath (truncatedFile), truncated.data(), truncated.size()));
    refused = importer.import (gc::toolkitFullPath (truncatedFile), "cut short", index, result);
    CHECK_FALSE (refused.ok);
    CHECK (refused.reason.contains ("cut-short.aif"));
    CHECK_MESSAGE (refused.reason.contains ("claims"), refused.reason);
    CHECK (index.size() == 1); // only the stereo entry landed

    // The same guard guards the audition path.
    gc::core::io::AuditionSource source;
    auto auditionRefused = source.load (fs, gc::toolkitFullPath (truncatedFile), 48000.0);
    CHECK_FALSE (auditionRefused.ok);
    CHECK_MESSAGE (auditionRefused.reason.contains ("claims"), auditionRefused.reason);
    CHECK_FALSE (source.isPlaying());

    dir.deleteRecursively();
}

//==============================================================================
// End to end: import -> asset command -> save/reopen with restored history.
//==============================================================================
TEST_CASE ("import then asset command through the controller: the asset set and history survive save/reopen")
{
    const auto dir = scratchDir ("import-controller");
    gc::testsupport::LogRecorder services;
    services.appData = gc::toolkitFullPath (dir.getChildFile (gc::toolkitText ("appdata")));
    gc::toolkitFile (services.appData).createDirectory();
    REQUIRE (gc::toolkitFile (gc::core::project::ProjectController::libraryStoreDirectoryFor (services)).createDirectory().wasOk());

    gc::shell::windows::PlainFsAdapter fs;

    // Import through the controller's own library wiring (AD-26 paths).
    const auto bytes = makeWavBytes (1, 48000, 960);
    const auto source = dir.getChildFile (gc::toolkitText ("kick.wav"));
    REQUIRE (gc::testsupport::writeFileBytes (fs, gc::toolkitFullPath (source), bytes.data(), bytes.size()));

    gc::core::project::LibraryIndex index;
    gc::core::project::Importer importer (fs, fs, gc::core::project::ProjectController::libraryStoreDirectoryFor (services));
    gc::core::project::Importer::Result result;
    REQUIRE (importer.import (gc::toolkitFullPath (source), "kick one-shot", index, result).ok);
    REQUIRE (index.setTags (result.hashHex, gc::StringArray { "smoke" }).ok);
    REQUIRE (index.save (fs, gc::core::project::ProjectController::libraryIndexPathFor (services)).ok);

    const gc::core::project::ProjectDoc expectedDoc = [&]
    {
        ProjectDoc d;
        d.tracks.push_back (makeTrack (1, "Kick"));
        d.assets.push_back ({ result.hashHex });
        return d;
    }();

    const auto project = dir.getChildFile (gc::toolkitText ("proj.gcp"));
    {
        gc::core::project::ProjectController controller (fs, services);
        REQUIRE (controller.create (gc::toolkitFullPath (project)).ok);
        REQUIRE (controller.undo().push (std::make_unique<gc::core::undo::AddTrackCommand> (makeTrack (1, "Kick"))).ok);
        REQUIRE (controller.undo().push (std::make_unique<gc::core::undo::AddAssetCommand> (gc::core::project::AssetRef { result.hashHex })).ok);

        // Added, undone, redone: the doc is identical at the boundary.
        REQUIRE (controller.undo().undo().ok);
        CHECK (controller.doc().assets.empty());
        REQUIRE (controller.undo().redo().ok);
        CHECK (controller.doc() == expectedDoc);

        REQUIRE (controller.save().ok);
        CHECK (controller.close().ok);
    }

    {
        gc::shell::windows::PlainFsAdapter freshFs;
        gc::core::project::ProjectController reopened (freshFs, services);
        REQUIRE (reopened.open (gc::toolkitFullPath (project)).ok);

        // The asset set is identical and the history restore rebuilt the asset op.
        CHECK (reopened.doc() == expectedDoc);
        CHECK (reopened.undo().depth() == 2);
        REQUIRE (reopened.undo().undo().ok);
        CHECK (reopened.doc().assets.empty());
        REQUIRE (reopened.undo().redo().ok);
        CHECK (reopened.doc() == expectedDoc);

        // The asset relinks by hash through the saved index.
        CHECK (reopened.relinkReport().missingHashes.empty());
        CHECK (reopened.relinkReport().resolvedHashes.size() == 1);
    }

    dir.deleteRecursively();
}

//==============================================================================
// Story 11 (CAP-3): the captured-audio entry points — the ONE importer's
// capture commit (the AD-9 canonical WAV hash, idempotent re-commit), the
// AD-19 trim/normalise mints (never in place; the source blob intact; the
// silence refusal), and the v3 recorded-origin marking.
//==============================================================================

TEST_CASE ("the capture commit hashes the CORE-PRODUCED canonical WAV and is idempotent")
{
    gc::shell::windows::PlainFsAdapter fs;
    const auto dir = scratchDir ("capture-commit");
    const auto store = dir.getChildFile (gc::toolkitText ("library"));
    REQUIRE (store.createDirectory().wasOk());

    gc::core::project::LibraryIndex index;
    gc::core::project::Importer importer (fs, fs, gc::toolkitFullPath (store));

    // The synthetic take: 480 frames of 48 kHz mono float — a marked ramp.
    constexpr std::int64_t takeFrames = 480;
    std::vector<float> pcm ((std::size_t) takeFrames, 0.0f);
    for (std::int64_t i = 0; i < takeFrames; ++i)
        pcm[(std::size_t) i] = (float) i / (float) takeFrames * 0.25f;
    const float* planar[1] = { pcm.data() };

    gc::core::project::Importer::Result committed;
    auto status = importer.importCapturedAudio (planar, takeFrames, 1, 48000, "Take 1", index, committed);
    INFO (status.reason);
    REQUIRE (status.ok);

    // The hash is the SHA-256 of the canonical container the writer produced —
    // verify the container bytes directly (32-bit float RIFF/WAVE, no metadata).
    std::vector<char> container;
    REQUIRE (gc::core::project::Importer::canonicalWavBytes (planar, takeFrames, 1, 48000, container).ok);
    const auto expectedHash = gc::SHA256 (container.data(), container.size()).toHexString();
    CHECK (committed.hashHex == expectedHash);
    CHECK (committed.hashHex.length() == 64);
    CHECK (committed.meta.format == "wav");
    CHECK (committed.meta.sampleRate == 48000);
    CHECK (committed.meta.channels == 1);
    CHECK (committed.meta.bits == 32);
    CHECK (committed.meta.lengthSamples == takeFrames);
    CHECK (index.nameFor (committed.hashHex) == "Take 1");
    CHECK (index.originFor (committed.hashHex) == "capture");
    CHECK (gc::testsupport::fileExists (fs, importer.blobPathFor (committed.hashHex)));

    // The blob decodes back to the SAME samples (sample-exact round trip).
    auto blobBytes = gc::testsupport::readFileBytes (fs, importer.blobPathFor (committed.hashHex));
    {
        // Decode through the guarded reader over the blob bytes.
        gc::core::project::GuardedReader guarded;
        gc::String guardReason;
        REQUIRE (gc::core::project::openGuardedReader (blobBytes, gc::core::kMaxDecodedSamples, guarded, guardReason).ok);
        REQUIRE (guarded.lengthSamples == takeFrames);
        gc::AudioBuffer<float> window (1, (int) takeFrames);
        float* pointers[1] = { window.getWritePointer (0) };
        REQUIRE (guarded.reader->read (pointers, 1, 0, (int) takeFrames));
        for (std::int64_t i = 0; i < takeFrames; ++i)
            CHECK (window.getSample (0, (int) i) == pcm[(std::size_t) i]);
    }

    // The idempotent re-commit: byte-identical PCM -> the SAME hash, the same
    // blob, ONE entry (the rename semantics update the display name).
    gc::core::project::Importer::Result recommitted;
    REQUIRE (importer.importCapturedAudio (planar, takeFrames, 1, 48000, "Take 2", index, recommitted).ok);
    CHECK (recommitted.hashHex == committed.hashHex);
    CHECK (recommitted.alreadyInStore);
    CHECK (recommitted.alreadyInIndex);
    CHECK (index.size() == 1);
    CHECK (index.nameFor (committed.hashHex) == "Take 2");
    CHECK (index.originFor (committed.hashHex) == "capture");   // the birth record never rewrites

    // An empty take has nothing to store — refused naming the reason.
    std::vector<float> empty (8, 0.0f);
    const float* emptyPlanar[1] = { empty.data() };
    gc::core::project::Importer::Result emptyResult;
    auto refused = importer.importCapturedAudio (emptyPlanar, 0, 1, 48000, "Take 0", index, emptyResult);
    CHECK_FALSE (refused.ok);
    CHECK (refused.reason.contains ("no frames"));
    CHECK (index.size() == 1);

    dir.deleteRecursively();
}

TEST_CASE ("the trim mint honors the range sample-exactly and leaves the source blob intact")
{
    gc::shell::windows::PlainFsAdapter fs;
    const auto dir = scratchDir ("capture-trim");
    const auto store = dir.getChildFile (gc::toolkitText ("library"));
    REQUIRE (store.createDirectory().wasOk());

    gc::core::project::LibraryIndex index;
    gc::core::project::Importer importer (fs, fs, gc::toolkitFullPath (store));

    constexpr std::int64_t takeFrames = 960;
    std::vector<float> pcm ((std::size_t) takeFrames, 0.0f);
    for (std::int64_t i = 0; i < takeFrames; ++i)
        pcm[(std::size_t) i] = (float) ((i % 240) + 1) / 240.0f * 0.5f;   // never silent, marked
    const float* planar[1] = { pcm.data() };
    gc::core::project::Importer::Result committed;
    REQUIRE (importer.importCapturedAudio (planar, takeFrames, 1, 48000, "Take 1", index, committed).ok);
    const auto sourceBlobBefore = gc::testsupport::readFileBytes (fs, importer.blobPathFor (committed.hashHex));

    // The mint: [240, 720) — 480 frames at the stored (granted) rate.
    gc::core::project::Importer::Result minted;
    auto status = importer.trimMint (committed.hashHex, 240, 720, "Take 1 (trimmed)", index, minted);
    INFO (status.reason);
    REQUIRE (status.ok);
    CHECK (minted.hashHex != committed.hashHex);            // a NEW hash (AD-19)
    CHECK (minted.meta.lengthSamples == 480);               // sample-exact
    CHECK (index.lookup (minted.hashHex));
    CHECK (index.nameFor (minted.hashHex) == "Take 1 (trimmed)");
    CHECK (index.originFor (minted.hashHex) == "capture");   // the mint inherits the source's marking

    // The mint's content is exactly the source's [240, 720) window.
    const auto mintedBytes = gc::testsupport::readFileBytes (fs, importer.blobPathFor (minted.hashHex));
    gc::core::project::GuardedReader guarded;
    gc::String guardReason;
    REQUIRE (gc::core::project::openGuardedReader (mintedBytes, gc::core::kMaxDecodedSamples, guarded, guardReason).ok);
    REQUIRE (guarded.lengthSamples == 480);
    gc::AudioBuffer<float> window (1, 480);
    float* pointers[1] = { window.getWritePointer (0) };
    REQUIRE (guarded.reader->read (pointers, 1, 0, 480));
    for (int i = 0; i < 480; ++i)
        CHECK (window.getSample (0, i) == pcm[(std::size_t) (240 + i)]);

    // The source blob is BYTE-IDENTICAL (never an in-place edit, AD-19).
    const auto sourceBlobAfter = gc::testsupport::readFileBytes (fs, importer.blobPathFor (committed.hashHex));
    REQUIRE (sourceBlobAfter.size() == sourceBlobBefore.size());
    CHECK (std::memcmp (sourceBlobAfter.data(), sourceBlobBefore.data(), sourceBlobAfter.size()) == 0);
    CHECK (index.lookup (committed.hashHex));   // the source entry stays

    // The inverted bounds refuse naming the bounds; nothing is created.
    gc::core::project::Importer::Result inverted;
    auto refused = importer.trimMint (committed.hashHex, 720, 240, "nope", index, inverted);
    CHECK_FALSE (refused.ok);
    CHECK (refused.reason.contains ("720"));
    CHECK (refused.reason.contains ("240"));
    refused = importer.trimMint (committed.hashHex, 100, 100, "nope", index, inverted);
    CHECK_FALSE (refused.ok);
    CHECK (index.size() == 2);

    dir.deleteRecursively();
}

TEST_CASE ("the normalise mint lands the peak at the fixed -1 dBFS target; a silent take refuses")
{
    gc::shell::windows::PlainFsAdapter fs;
    const auto dir = scratchDir ("capture-normalise");
    const auto store = dir.getChildFile (gc::toolkitText ("library"));
    REQUIRE (store.createDirectory().wasOk());

    gc::core::project::LibraryIndex index;
    gc::core::project::Importer importer (fs, fs, gc::toolkitFullPath (store));

    // A quiet take peaking at 0.1 (well below the -1 dBFS target).
    constexpr std::int64_t takeFrames = 480;
    std::vector<float> pcm ((std::size_t) takeFrames, 0.0f);
    for (std::int64_t i = 0; i < takeFrames; ++i)
        pcm[(std::size_t) i] = (i % 2 == 0 ? 0.1f : -0.05f);
    const float* planar[1] = { pcm.data() };
    gc::core::project::Importer::Result committed;
    REQUIRE (importer.importCapturedAudio (planar, takeFrames, 1, 48000, "Take 1", index, committed).ok);
    const auto sourceBlobBefore = gc::testsupport::readFileBytes (fs, importer.blobPathFor (committed.hashHex));

    gc::core::project::Importer::Result minted;
    auto status = importer.normaliseMint (committed.hashHex, "Take 1 (normalised)", index, minted);
    INFO (status.reason);
    REQUIRE (status.ok);
    CHECK (minted.hashHex != committed.hashHex);
    CHECK (minted.meta.lengthSamples == takeFrames);
    CHECK (index.nameFor (minted.hashHex) == "Take 1 (normalised)");

    // The minted peak sits at the pinned -1 dBFS target (a straight multiply:
    // every scaled sample is the source times the ONE constant, exactly).
    std::vector<gc::core::project::Importer::PeakBucket> peaks;
    REQUIRE (importer.readPeaks (minted.hashHex, 1, peaks).ok);
    REQUIRE (peaks.size() == 1);
    CHECK (peaks[0].maxValue == doctest::Approx (gc::core::kNormaliseTargetLinear).epsilon (1.0e-6));
    CHECK (peaks[0].minValue == doctest::Approx (-0.05f * (gc::core::kNormaliseTargetLinear / 0.1f)).epsilon (1.0e-6));

    // The source blob is byte-identical; the source entry stays (AD-19).
    const auto sourceBlobAfter = gc::testsupport::readFileBytes (fs, importer.blobPathFor (committed.hashHex));
    REQUIRE (sourceBlobAfter.size() == sourceBlobBefore.size());
    CHECK (std::memcmp (sourceBlobAfter.data(), sourceBlobBefore.data(), sourceBlobAfter.size()) == 0);

    // A silent take (peak 0) refuses naming the reason — no gain exists.
    std::vector<float> silence ((std::size_t) takeFrames, 0.0f);
    const float* silencePlanar[1] = { silence.data() };
    gc::core::project::Importer::Result silentTake;
    REQUIRE (importer.importCapturedAudio (silencePlanar, takeFrames, 1, 48000, "Take silent", index, silentTake).ok);
    gc::core::project::Importer::Result notMinted;
    auto refused = importer.normaliseMint (silentTake.hashHex, "Take silent (normalised)", index, notMinted);
    CHECK_FALSE (refused.ok);
    CHECK (refused.reason.contains ("silent"));
    CHECK_FALSE (index.nameFor (silentTake.hashHex).contains ("normalised"));
    CHECK (index.size() == 3);

    dir.deleteRecursively();
}

TEST_CASE ("a v2 index migrates to v3 with the origin defaulted; a v3 origin round-trips exactly")
{
    gc::shell::windows::PlainFsAdapter fs;
    const auto dir = scratchDir ("index-v3");
    const auto indexFile = dir.getChildFile (gc::toolkitText ("library-index.json"));

    // A story-4 v2 file: entries carry hash+name+tags+meta (no origin field).
    const auto v2 = gc::String (R"({ "format_version": 2, "entries": [ { "hash": ")")
                    + gc::String::repeatedString ("b", 64)
                    + R"(", "name": "snare one-shot", "tags": ["drums"],
                        "meta": { "format": "wav", "sample_rate": 48000, "channels": 1, "bits": 16, "length_samples": 24000 } } ] })";
    REQUIRE (gc::core::project::writeAtomically (fs, gc::toolkitFullPath (indexFile), v2).ok);

    gc::core::project::LibraryIndex index;
    REQUIRE (index.load (fs, gc::toolkitFullPath (indexFile)).ok);
    CHECK (index.size() == 1);
    // The v2->v3 migration: the origin defaults to "import" (the marking did
    // not exist yet); tags/meta survive.
    const auto migrated = index.entries();
    REQUIRE (migrated.size() == 1);
    CHECK (migrated[0].origin == "import");
    CHECK (migrated[0].hasMeta);
    CHECK (migrated[0].meta.sampleRate == 48000);
    CHECK (migrated[0].tags.size() == 1);

    // The next save stamps 3 and the origin round-trips exactly.
    REQUIRE (index.save (fs, gc::toolkitFullPath (indexFile)).ok);
    const auto saved = gc::testsupport::readFileBytes (fs, gc::toolkitFullPath (indexFile));
    const auto parsed = gc::Json::parse (gc::String::fromUTF8 (saved.data(), (int) saved.size()));
    CHECK ((int) parsed.getProperty ("format_version", gc::var (0)) == 3);

    // A capture-marked entry round-trips its "capture" origin exactly.
    gc::core::project::LibraryIndex::FormatMeta captureMeta;
    captureMeta.format = "wav";
    captureMeta.sampleRate = 48000;
    captureMeta.channels = 1;
    captureMeta.bits = 32;
    captureMeta.lengthSamples = 480;
    REQUIRE (index.registerImported (gc::String::repeatedString ("c", 64), "Take 1", captureMeta, "capture").ok);
    REQUIRE (index.save (fs, gc::toolkitFullPath (indexFile)).ok);
    gc::core::project::LibraryIndex reloaded;
    REQUIRE (reloaded.load (fs, gc::toolkitFullPath (indexFile)).ok);
    CHECK (reloaded.originFor (gc::String::repeatedString ("c", 64)) == "capture");
    CHECK (reloaded.originFor (gc::String::repeatedString ("b", 64)) == "import");

    // A v3 file whose entry carries an unknown origin refuses naming the field.
    const auto badOrigin = R"({ "format_version": 3, "entries": [ { "hash": ")"
                           + gc::String::repeatedString ("d", 64) + R"(", "name": "x", "origin": "live" } ] })";
    REQUIRE (gc::core::project::writeAtomically (fs, gc::toolkitFullPath (indexFile), badOrigin).ok);
    gc::core::project::LibraryIndex refused;
    auto status = refused.load (fs, gc::toolkitFullPath (indexFile));
    CHECK_FALSE (status.ok);
    CHECK (status.reason.contains ("origin"));

    dir.deleteRecursively();
}


//==============================================================================
// Story 15 (CAP-11): the canonical PCM stream cache — the ONE mint's
// determinism, idempotence, rate conversion and wrong-length re-mint.
//==============================================================================

TEST_CASE ("story 15: the stream cache mint is byte-deterministic, idempotent and re-mints a wrong-length cache")
{
    gc::shell::windows::PlainFsAdapter fs;
    gc::testsupport::LogRecorder services;
    services.appData = gc::toolkitFullPath (gc::toolkitFile ("appdata"));
    const auto dir = scratchDir ("stream-cache");
    REQUIRE (dir.createDirectory().wasOk());
    // The mint's directory rule: the shell owns <store>/stream.
    const auto streamDir = dir.getChildFile (gc::toolkitText (gc::core::project::Importer::kStreamCacheDirName));
    REQUIRE (streamDir.createDirectory().wasOk());

    // A mono source at 48 kHz (the direct decode walk — no conversion).
    const std::size_t frames = 3000;
    std::vector<float> pcm (frames, 0.25f);
    std::vector<char> container;
    REQUIRE (gc::core::project::Importer::canonicalWavBytes (
                 std::vector<const float*> { pcm.data() }.data(), (std::int64_t) frames, 1, 48000, container).ok);
    const gc::String hash = gc::SHA256 (container.data(), container.size()).toHexString();
    REQUIRE (gc::core::project::writeAtomically (fs, gc::toolkitFullPath (dir.getChildFile (gc::toolkitText (hash))), container.data(), container.size()).ok);

    gc::core::project::LibraryIndex index;
    gc::core::project::Importer importer (fs, fs, gc::toolkitFullPath (dir));

    // The mint: stereo-interleaved float32, no header, byte length = frames×8.
    gc::String cachePath;
    std::int64_t cacheFrames = 0;
    gc::String reason;
    REQUIRE (importer.mintStreamCache (hash, 48000, cachePath, cacheFrames, reason).ok);
    CHECK (cacheFrames == (std::int64_t) frames);
    CHECK (cachePath == gc::core::project::Importer::streamCachePathFor (gc::toolkitFullPath (dir), hash, 48000));

    std::vector<char> cacheBytes;
    {
        gc::core::io::FileHandle handle = gc::core::io::kInvalidFileHandle;
        REQUIRE (fs.open (cachePath, gc::core::io::FileAccessMode::read, handle).ok);
        char chunk[4096];
        for (;;)
        {
            std::size_t got = 0;
            REQUIRE (fs.read (handle, chunk, sizeof (chunk), got).ok);
            if (got == 0)
                break;
            cacheBytes.insert (cacheBytes.end(), chunk, chunk + got);
        }
        REQUIRE (fs.close (handle).ok);
    }
    const bool canonical = cacheBytes.size() == (std::size_t) frames * 8;
    CHECK (canonical);
    const auto* cacheFloats = reinterpret_cast<const float*> (cacheBytes.data());
    CHECK (cacheFloats[0] == 0.25f);
    CHECK (cacheFloats[1] == 0.25f);   // mono duplicates channel 0
    CHECK (cacheFloats[(std::size_t) frames * 2 - 1] == 0.25f);

    // Idempotence: the re-mint reuses the cache (the same bytes, no rewrite).
    gc::String cachePath2;
    std::int64_t cacheFrames2 = 0;
    REQUIRE (importer.mintStreamCache (hash, 48000, cachePath2, cacheFrames2, reason).ok);
    CHECK (cacheFrames2 == cacheFrames);    std::vector<char> cacheBytes2;
    {
        gc::core::io::FileHandle handle = gc::core::io::kInvalidFileHandle;
        REQUIRE (fs.open (cachePath2, gc::core::io::FileAccessMode::read, handle).ok);
        char chunk[4096];
        for (;;)
        {
            std::size_t got = 0;
            REQUIRE (fs.read (handle, chunk, sizeof (chunk), got).ok);
            if (got == 0)
                break;
            cacheBytes2.insert (cacheBytes2.end(), chunk, chunk + got);
        }
        REQUIRE (fs.close (handle).ok);
    }
    CHECK (cacheBytes2 == cacheBytes);   // byte-identical (deterministic + reused)

    // A wrong-length (truncated) cache is never trusted: re-minted.
    {
        REQUIRE (fs.remove (cachePath).ok);
        REQUIRE (gc::core::project::writeAtomically (fs, cachePath, cacheBytes.data(), cacheBytes.size() / 2).ok);
    }
    gc::String cachePath3;
    std::int64_t cacheFrames3 = 0;
    REQUIRE (importer.mintStreamCache (hash, 48000, cachePath3, cacheFrames3, reason).ok);
    CHECK (cacheFrames3 == cacheFrames);
    std::vector<char> cacheBytes3;
    {
        gc::core::io::FileHandle handle = gc::core::io::kInvalidFileHandle;
        REQUIRE (fs.open (cachePath3, gc::core::io::FileAccessMode::read, handle).ok);
        char chunk[4096];
        for (;;)
        {
            std::size_t got = 0;
            REQUIRE (fs.read (handle, chunk, sizeof (chunk), got).ok);
            if (got == 0)
                break;
            cacheBytes3.insert (cacheBytes3.end(), chunk, chunk + got);
        }
        REQUIRE (fs.close (handle).ok);
    }
    CHECK (cacheBytes3 == cacheBytes);   // the re-mint restored the exact bytes

    // The rate conversion: a 24 kHz source at a 48 kHz project rate doubles.
    const std::size_t halfFrames = 1500;
    std::vector<float> half (halfFrames, 0.5f);
    std::vector<char> halfContainer;
    REQUIRE (gc::core::project::Importer::canonicalWavBytes (
                 std::vector<const float*> { half.data() }.data(), (std::int64_t) halfFrames, 1, 24000, halfContainer).ok);
    const gc::String halfHash = gc::SHA256 (halfContainer.data(), halfContainer.size()).toHexString();
    REQUIRE (gc::core::project::writeAtomically (fs, gc::toolkitFullPath (dir.getChildFile (gc::toolkitText (halfHash))), halfContainer.data(), halfContainer.size()).ok);
    gc::String halfPath;
    std::int64_t halfOut = 0;
    REQUIRE (importer.mintStreamCache (halfHash, 48000, halfPath, halfOut, reason).ok);
    CHECK (halfOut == (std::int64_t) halfFrames * 2);   // the shared rule's floored length
    std::vector<char> halfBytes;
    {
        gc::core::io::FileHandle handle = gc::core::io::kInvalidFileHandle;
        REQUIRE (fs.open (halfPath, gc::core::io::FileAccessMode::read, handle).ok);
        char chunk[4096];
        for (;;)
        {
            std::size_t got = 0;
            REQUIRE (fs.read (handle, chunk, sizeof (chunk), got).ok);
            if (got == 0)
                break;
            halfBytes.insert (halfBytes.end(), chunk, chunk + got);
        }
        REQUIRE (fs.close (handle).ok);
    }
    CHECK (halfBytes.size() == (std::size_t) halfOut * 8);
    const auto* halfFloats = reinterpret_cast<const float*> (halfBytes.data());
    CHECK (halfFloats[1000] > 0.4f);   // past the interpolator's ramp-in, the values sit near the source's constant
    CHECK (halfFloats[1000] < 0.6f);
    CHECK (halfFloats[1001] == halfFloats[1000]);   // mono duplicates channel 0 in the cache
    gc::ignoreUnused (halfFloats);

    // The STEREO sources: the cache's interleaved right channel is the
    // source's channel 1 (same-rate AND rate-conversion).
    {
        const std::size_t stereoFrames = 2000;
        std::vector<float> leftChannel (stereoFrames, 0.3f);
        std::vector<float> rightChannel (stereoFrames, 0.7f);
        std::vector<const float*> planar { leftChannel.data(), rightChannel.data() };
        std::vector<char> stereoContainer;
        REQUIRE (gc::core::project::Importer::canonicalWavBytes (planar.data(), (std::int64_t) stereoFrames,
                                                                 2, 48000, stereoContainer).ok);
        const gc::String stereoHash = gc::SHA256 (stereoContainer.data(), stereoContainer.size()).toHexString();
        REQUIRE (gc::core::project::writeAtomically (fs, gc::toolkitFullPath (dir.getChildFile (gc::toolkitText (stereoHash))),
                                                     stereoContainer.data(), stereoContainer.size()).ok);
        gc::String stereoPath;
        std::int64_t stereoOut = 0;
        REQUIRE (importer.mintStreamCache (stereoHash, 48000, stereoPath, stereoOut, reason).ok);
        CHECK (stereoOut == (std::int64_t) stereoFrames);
        std::vector<char> stereoBytes;
        {
            gc::core::io::FileHandle handle = gc::core::io::kInvalidFileHandle;
            REQUIRE (fs.open (stereoPath, gc::core::io::FileAccessMode::read, handle).ok);
            char chunk[4096];
            for (;;)
            {
                std::size_t got = 0;
                REQUIRE (fs.read (handle, chunk, sizeof (chunk), got).ok);
                if (got == 0)
                    break;
                stereoBytes.insert (stereoBytes.end(), chunk, chunk + got);
            }
            REQUIRE (fs.close (handle).ok);
        }
        REQUIRE (stereoBytes.size() == (std::size_t) stereoOut * 8);
        const auto* stereoFloats = reinterpret_cast<const float*> (stereoBytes.data());
        // The known frame: interleaved [2k] = ch0, [2k+1] = ch1.
        constexpr std::size_t kFrame = 1234;
        CHECK (stereoFloats[kFrame * 2] == 0.3f);
        CHECK (stereoFloats[kFrame * 2 + 1] == 0.7f);
    }
    {
        // The rate-conversion leg: a 24 kHz STEREO source doubles to 48 kHz.
        const std::size_t stereoFrames = 1500;
        std::vector<float> leftChannel (stereoFrames, 0.2f);
        std::vector<float> rightChannel (stereoFrames, 0.8f);
        std::vector<const float*> planar { leftChannel.data(), rightChannel.data() };
        std::vector<char> stereoContainer;
        REQUIRE (gc::core::project::Importer::canonicalWavBytes (planar.data(), (std::int64_t) stereoFrames,
                                                                 2, 24000, stereoContainer).ok);
        const gc::String stereoHash = gc::SHA256 (stereoContainer.data(), stereoContainer.size()).toHexString();
        REQUIRE (gc::core::project::writeAtomically (fs, gc::toolkitFullPath (dir.getChildFile (gc::toolkitText (stereoHash))),
                                                     stereoContainer.data(), stereoContainer.size()).ok);
        gc::String stereoPath;
        std::int64_t stereoOut = 0;
        REQUIRE (importer.mintStreamCache (stereoHash, 48000, stereoPath, stereoOut, reason).ok);
        CHECK (stereoOut == (std::int64_t) stereoFrames * 2);
        std::vector<char> stereoBytes;
        {
            gc::core::io::FileHandle handle = gc::core::io::kInvalidFileHandle;
            REQUIRE (fs.open (stereoPath, gc::core::io::FileAccessMode::read, handle).ok);
            char chunk[4096];
            for (;;)
            {
                std::size_t got = 0;
                REQUIRE (fs.read (handle, chunk, sizeof (chunk), got).ok);
                if (got == 0)
                    break;
                stereoBytes.insert (stereoBytes.end(), chunk, chunk + got);
            }
            REQUIRE (fs.close (handle).ok);
        }
        REQUIRE (stereoBytes.size() == (std::size_t) stereoOut * 8);
        const auto* stereoFloats = reinterpret_cast<const float*> (stereoBytes.data());
        // Past the ramp-in, both channels sit near their source constants.
        CHECK (stereoFloats[2000] > 0.1f);
        CHECK (stereoFloats[2000] < 0.3f);
        CHECK (stereoFloats[2001] > 0.7f);
        CHECK (stereoFloats[2001] < 0.9f);
    }

    // A missing stream directory is a visible refusal naming the path.
    const auto otherStore = dir.getChildFile (gc::toolkitText ("nostore"));
    REQUIRE (otherStore.createDirectory().wasOk());
    REQUIRE (gc::core::project::writeAtomically (fs, gc::toolkitFullPath (otherStore.getChildFile (gc::toolkitText (hash))),
                                                 container.data(), container.size()).ok);
    gc::core::project::Importer orphanImporter (fs, fs, gc::toolkitFullPath (otherStore));
    gc::String orphanPath;
    std::int64_t orphanFrames = 0;
    CHECK_FALSE (orphanImporter.mintStreamCache (hash, 48000, orphanPath, orphanFrames, reason).ok);
    CHECK (reason.contains ("stream cache directory"));

    dir.deleteRecursively();
}

//==============================================================================
// Regression (2026-12-10, hands-check W86): the mint's sliding-buffer walk.
// The refill check subtracted the LOCAL buffer start from a GLOBAL consumption,
// so after the first compaction it believed a full window was available and the
// Catmull-Rom interpolator read ~3.7k samples past the allocation - the Windows
// shell died on the first assign-to-track of a real sample. Every earlier
// fixture finished before the first compaction, so nothing caught it.
//==============================================================================

TEST_CASE ("story 15 regression: a LONG rate-converted source mints every frame through the compaction walk")
{
    gc::shell::windows::PlainFsAdapter fs;
    gc::testsupport::LogRecorder services;
    services.appData = gc::toolkitFullPath (gc::toolkitFile ("appdata"));
    const auto dir = scratchDir ("stream-cache-long");
    REQUIRE (dir.createDirectory().wasOk());
    REQUIRE (dir.getChildFile (gc::toolkitText (gc::core::project::Importer::kStreamCacheDirName)).createDirectory().wasOk());

    // 40,000 frames at 44.1 kHz -> 43,537 at 48 kHz: ~10 output batches, so the
    // compaction path runs repeatedly (the crash point was batch 7).
    const std::size_t frames = 40000;
    std::vector<float> pcm (frames, 0.5f);
    std::vector<char> container;
    REQUIRE (gc::core::project::Importer::canonicalWavBytes (
                 std::vector<const float*> { pcm.data() }.data(), (std::int64_t) frames, 1, 44100, container).ok);
    const gc::String hash = gc::SHA256 (container.data(), container.size()).toHexString();
    REQUIRE (gc::core::project::writeAtomically (fs, gc::toolkitFullPath (dir.getChildFile (gc::toolkitText (hash))),
                                                 container.data(), container.size()).ok);

    gc::core::project::Importer importer (fs, fs, gc::toolkitFullPath (dir));
    gc::String cachePath;
    std::int64_t cacheFrames = 0;
    gc::String reason;
    REQUIRE (importer.mintStreamCache (hash, 48000, cachePath, cacheFrames, reason).ok);

    const std::int64_t expected = (std::int64_t) frames * 48000 / 44100;   // the shared floored rule
    CHECK (cacheFrames == expected);

    std::vector<char> bytes;
    {
        gc::core::io::FileHandle handle = gc::core::io::kInvalidFileHandle;
        REQUIRE (fs.open (cachePath, gc::core::io::FileAccessMode::read, handle).ok);
        char chunk[4096];
        for (;;)
        {
            std::size_t got = 0;
            REQUIRE (fs.read (handle, chunk, sizeof (chunk), got).ok);
            if (got == 0)
                break;
            bytes.insert (bytes.end(), chunk, chunk + got);
        }
        REQUIRE (fs.close (handle).ok);
    }
    REQUIRE (bytes.size() == (std::size_t) expected * 8);
    const auto* out = reinterpret_cast<const float*> (bytes.data());

    // Nothing read past the window survives: every sample is finite and in range.
    bool allFinite = true;
    for (std::size_t i = 0; i < bytes.size() / sizeof (float); ++i)
        allFinite = allFinite && std::isfinite (out[i]);
    CHECK (allFinite);

    // A constant source stays constant through the kernel, long past the first
    // compactions and on both interleaved channels (mono duplicates ch0).
    for (const std::size_t frame : { (std::size_t) 10000, (std::size_t) 25000, (std::size_t) 40000 })
    {
        CHECK (out[frame * 2] > 0.45f);
        CHECK (out[frame * 2] < 0.55f);
        CHECK (out[frame * 2 + 1] == out[frame * 2]);
    }

    dir.deleteRecursively();
}

//==============================================================================
// Regression (2026-12-10): the shell's library-row lookup. entries() returns a
// COPY, so the shells' old `for (auto& e : index.entries()) return &e;` handed
// out a pointer into a destroyed temporary (ASan: heap-use-after-free on the
// library row click). find() hands back the index's own storage.
//==============================================================================

TEST_CASE ("the library index find() hands back stable storage (entries() is a copy)")
{
    gc::core::project::LibraryIndex index;
    gc::core::project::LibraryIndex::FormatMeta meta;
    meta.format = "wav";
    meta.sampleRate = 44100;
    meta.channels = 2;
    meta.bits = 24;
    meta.lengthSamples = 12345;

    const gc::String hashA (gc::String::repeatedString ("ab", 32).toLowerCase());
    const gc::String hashB (gc::String::repeatedString ("cd", 32).toLowerCase());
    REQUIRE (index.registerImported (hashA, "Row A", meta).ok);
    REQUIRE (index.registerImported (hashB, "Row B", meta).ok);

    const auto* row = index.find (hashA);
    REQUIRE (row != nullptr);
    CHECK (row->name == "Row A");
    CHECK (row->meta.lengthSamples == 12345);
    CHECK (row->meta.sampleRate == 44100);

    // The pointer survives calls that build copies (the old UAF's trigger).
    const auto copy = index.entries();
    CHECK (copy.size() == 2);
    gc::ignoreUnused (index.nameFor (hashA));

    CHECK (row->name == "Row A");   // still the index's storage
    CHECK (row->hashHex == hashA);
    CHECK (index.find (hashA.toUpperCase()) == row);   // canonical lookup

    CHECK (index.find (gc::String::repeatedString ("0", 64)) == nullptr);
}

//==============================================================================
// Story 24 A9: the 500-file import clause's functional half (headlessly, on
// MemoryFs). No wall-clock assertion — the clause has no time bound.
//==============================================================================

TEST_CASE ("story 24 A9: 500 distinct imports land as 500 blobs and 500 entries; a second pass adds nothing")
{
    gc::testsupport::MemoryFs fs;
    fs.directories["/store"] = true;   // the shell owns directory creation
    gc::core::project::LibraryIndex index;
    gc::core::project::Importer importer (fs, fs, "/store");

    constexpr int kFileCount = 500;
    std::vector<gc::String> paths;
    paths.reserve (kFileCount);
    for (int i = 0; i < kFileCount; ++i)
    {
        const auto bytes = makeWavBytes (1, 48000, 100 + i);
        const auto path = gc::String ("/src/take-") + gc::String (i) + ".wav";
        REQUIRE (gc::testsupport::writeFileBytes (fs, path, bytes.data(), bytes.size()));
        paths.push_back (path);

        gc::core::project::Importer::Result result;
        REQUIRE (importer.import (path, "take " + gc::String (i), index, result).ok);
        CHECK_FALSE (result.alreadyInStore);
        CHECK_FALSE (result.alreadyInIndex);
        CHECK (result.meta.format == "wav");
        CHECK (result.meta.sampleRate == 48000);
        CHECK (result.meta.channels == 1);
        CHECK (result.meta.bits == 16);
        CHECK (result.meta.lengthSamples == 100 + i);
        CHECK (result.hashHex.length() == 64);
    }
    CHECK (index.size() == kFileCount);
    auto blobCount = [&fs] () -> int
    {
        int count = 0;
        for (const auto& entry : fs.files)
            if (! entry.first.startsWith ("/src/"))
                ++count;
        return count;
    };
    CHECK (blobCount() == kFileCount);

    // A second pass over the same 500 files is idempotent: nothing added.
    for (int i = kFileCount - 1; i >= 0; --i)
    {
        gc::core::project::Importer::Result result;
        REQUIRE (importer.import (paths[(std::size_t) i], "take " + gc::String (i), index, result).ok);
        CHECK (result.alreadyInStore);
        CHECK (result.alreadyInIndex);
    }
    CHECK (index.size() == kFileCount);
    CHECK (blobCount() == kFileCount);
}
//==============================================================================
// Story 44: own WAV/AIFF/MP3 readers and the story-40 decode fixtures
//==============================================================================

namespace
{
std::vector<char> readEpic3AudioFile (const std::string& fileName)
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

std::vector<std::string> splitManifestTabs (const std::string& line)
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

void appendFloatLE (std::vector<char>& out, float value)
{
    std::uint32_t raw = 0;
    std::memcpy (&raw, &value, sizeof raw);
    for (int shift = 0; shift < 32; shift += 8)
        out.push_back (static_cast<char> ((raw >> shift) & 0xFFu));
}

float floatAt (const std::vector<char>& bytes, std::size_t offset)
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

std::vector<char> makePcm8Wav (int rate, const std::vector<std::uint8_t>& samples)
{
    std::vector<char> bytes;
    const auto dataBytes = static_cast<std::uint32_t> (samples.size());
    bytes.insert (bytes.end(), { 'R', 'I', 'F', 'F' });
    pushU32 (bytes, 36u + dataBytes);
    bytes.insert (bytes.end(), { 'W', 'A', 'V', 'E' });
    bytes.insert (bytes.end(), { 'f', 'm', 't', ' ' });
    pushU32 (bytes, 16u);
    pushU16 (bytes, 1u);
    pushU16 (bytes, 1u);
    pushU32 (bytes, static_cast<std::uint32_t> (rate));
    pushU32 (bytes, static_cast<std::uint32_t> (rate));
    pushU16 (bytes, 1u);
    pushU16 (bytes, 8u);
    bytes.insert (bytes.end(), { 'd', 'a', 't', 'a' });
    pushU32 (bytes, dataBytes);
    for (const auto sample : samples)
        bytes.push_back (static_cast<char> (sample));
    return bytes;
}

std::vector<char> makeExtensibleFloatWav()
{
    std::vector<char> fmt;
    pushU16 (fmt, 0xFFFEu);
    pushU16 (fmt, 1u);
    pushU32 (fmt, 48000u);
    pushU32 (fmt, 48000u * 4u);
    pushU16 (fmt, 4u);
    pushU16 (fmt, 32u);
    pushU16 (fmt, 22u);              // cbSize
    pushU16 (fmt, 32u);              // wValidBitsPerSample
    pushU32 (fmt, 4u);               // dwChannelMask
    const std::uint8_t floatGuid[16] { 0x03, 0x00, 0x00, 0x00, 0x00, 0x00, 0x10, 0x00,
                                       0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71 };
    fmt.insert (fmt.end(), reinterpret_cast<const char*> (floatGuid),
                reinterpret_cast<const char*> (floatGuid) + 16);

    std::vector<char> data;
    appendFloatLE (data, 0.25f);
    appendFloatLE (data, -0.5f);

    std::vector<char> bytes;
    bytes.insert (bytes.end(), { 'R', 'I', 'F', 'F' });
    pushU32 (bytes, static_cast<std::uint32_t> (4u + (8u + fmt.size()) + (8u + data.size())));
    bytes.insert (bytes.end(), { 'W', 'A', 'V', 'E' });
    bytes.insert (bytes.end(), { 'f', 'm', 't', ' ' });
    pushU32 (bytes, static_cast<std::uint32_t> (fmt.size()));
    bytes.insert (bytes.end(), fmt.begin(), fmt.end());
    bytes.insert (bytes.end(), { 'd', 'a', 't', 'a' });
    pushU32 (bytes, static_cast<std::uint32_t> (data.size()));
    bytes.insert (bytes.end(), data.begin(), data.end());
    return bytes;
}

std::vector<char> makeAifcBytes (const char* compression, int channels, int bits,
                                 const std::vector<char>& sampleData)
{
    std::vector<char> bytes;
    const std::uint32_t frames = static_cast<std::uint32_t> (
        (bits > 0 && channels > 0) ? (sampleData.size() / (static_cast<std::size_t> (bits / 8) * static_cast<std::size_t> (channels))) : 0u);
    const std::uint32_t commLength = compression != nullptr ? 22u : 18u;

    bytes.insert (bytes.end(), { 'F', 'O', 'R', 'M' });
    pushU32Be (bytes, static_cast<std::uint32_t> (4u + (8u + commLength) + (8u + 8u + sampleData.size())));
    bytes.insert (bytes.end(), { 'A', 'I', 'F', compression != nullptr ? 'C' : 'F' });

    bytes.insert (bytes.end(), { 'C', 'O', 'M', 'M' });
    pushU32Be (bytes, commLength);
    pushU16Be (bytes, static_cast<std::uint16_t> (channels));
    pushU32Be (bytes, frames);
    pushU16Be (bytes, static_cast<std::uint16_t> (bits));
    pushExtended80 (bytes, 44100.0);
    if (compression != nullptr)
        bytes.insert (bytes.end(), compression, compression + 4);

    bytes.insert (bytes.end(), { 'S', 'S', 'N', 'D' });
    pushU32Be (bytes, static_cast<std::uint32_t> (8u + sampleData.size()));
    pushU32Be (bytes, 0u);
    pushU32Be (bytes, 0u);
    bytes.insert (bytes.end(), sampleData.begin(), sampleData.end());
    return bytes;
}
} // namespace

TEST_CASE ("story 44: every story-40 WAV/AIFF fixture decodes bit-identically; MP3 decodes with its metadata")
{
    const auto manifest = readEpic3AudioFile ("manifest.tsv");
    const std::string text (manifest.begin(), manifest.end());

    std::size_t decodableRows = 0;
    std::size_t refusedRows = 0;
    std::size_t lineStart = 0;
    while (lineStart <= text.size())
    {
        const auto lineEnd = text.find ('\n', lineStart);
        std::string line = lineEnd == std::string::npos ? text.substr (lineStart)
                                                        : text.substr (lineStart, lineEnd - lineStart);
        if (! line.empty() && line.back() == '\r')
            line.pop_back();
        if (lineEnd == std::string::npos)
            break;
        lineStart = lineEnd + 1;
        if (line.empty() || line.rfind ("name\t", 0) == 0)
            continue;

        const auto fields = splitManifestTabs (line);
        REQUIRE (fields.size() >= 11);
        const std::string& name = fields[0];

        if (fields[1] == "refused")
        {
            const auto bytes = readEpic3AudioFile (name + ".bin");
            CHECK (gc::makeWavReader (bytes.data(), bytes.size()) == nullptr);
            CHECK (gc::makeAiffReader (bytes.data(), bytes.size()) == nullptr);
            CHECK (gc::makeMp3Reader (bytes.data(), bytes.size()) == nullptr);

            gc::core::project::GuardedReader guarded;
            gc::String reason;
            const auto status = gc::core::project::openGuardedReader (bytes, 10'000'000, guarded, reason);
            CHECK_FALSE (status.ok);
            INFO (reason);
            CHECK (reason.toStdString() == fields[10]);
            ++refusedRows;
            continue;
        }

        const auto bytes = readEpic3AudioFile (name + ".bin");
        std::unique_ptr<gc::AudioReader> reader;
        if (fields[1] == "wav")
            reader = gc::makeWavReader (bytes.data(), bytes.size());
        else if (fields[1] == "aiff")
            reader = gc::makeAiffReader (bytes.data(), bytes.size());
        else if (fields[1] == "mp3")
            reader = gc::makeMp3Reader (bytes.data(), bytes.size());

        INFO (name);
        REQUIRE (reader != nullptr);

        const int channels = std::stoi (fields[2]);
        const int rate = std::stoi (fields[3]);
        const unsigned int bits = static_cast<unsigned int> (std::stoul (fields[4]));
        const std::int64_t samples = std::stoll (fields[5]);

        CHECK (static_cast<int> (reader->numChannels) == channels);
        CHECK (reader->sampleRate == static_cast<double> (rate));
        CHECK (reader->bitsPerSample == bits);
        CHECK (reader->lengthInSamples == samples);

        std::vector<float> planar (static_cast<std::size_t> (channels) * static_cast<std::size_t> (samples), 0.0f);
        std::int64_t done = 0;
        while (done < samples)
        {
            const int chunk = static_cast<int> (std::min<std::int64_t> (4096, samples - done));
            std::vector<float*> pointers (static_cast<std::size_t> (channels));
            for (int ch = 0; ch < channels; ++ch)
                pointers[static_cast<std::size_t> (ch)] = planar.data()
                                                          + static_cast<std::size_t> (ch) * static_cast<std::size_t> (samples)
                                                          + static_cast<std::size_t> (done);
            REQUIRE (reader->read (pointers.data(), channels, done, chunk));
            done += chunk;
        }

        std::vector<char> interleaved;
        interleaved.reserve (static_cast<std::size_t> (samples) * static_cast<std::size_t> (channels) * 4u);
        for (std::int64_t i = 0; i < samples; ++i)
            for (int ch = 0; ch < channels; ++ch)
                appendFloatLE (interleaved, planar[static_cast<std::size_t> (ch) * static_cast<std::size_t> (samples)
                                                   + static_cast<std::size_t> (i)]);

        const auto expected = readEpic3AudioFile (name + ".decoded.f32");
        REQUIRE (interleaved.size() == expected.size());

        if (fields[1] == "mp3")
        {
            float maxDifference = 0.0f;
            bool allFinite = true;
            for (std::size_t offset = 0; offset < expected.size(); offset += 4)
            {
                const float own = floatAt (interleaved, offset);
                const float recorded = floatAt (expected, offset);
                if (! std::isfinite (own))
                    allFinite = false;
                maxDifference = std::max (maxDifference, std::fabs (own - recorded));
            }
            CHECK (allFinite);
            std::printf ("[story 44 AC2] mp3 max |own - recorded| = %.9g over %zu samples\n",
                         static_cast<double> (maxDifference), expected.size() / 4);
        }
        else
        {
            CHECK (std::memcmp (interleaved.data(), expected.data(), expected.size()) == 0);
            CHECK (gc::SHA256 (interleaved.data(), interleaved.size()).toHexString().toStdString() == fields[6]);
        }
        ++decodableRows;
    }

    CHECK (decodableRows == 10);
    CHECK (refusedRows == 1);
}

TEST_CASE ("story 44: WAV reader handles 8-bit, extensible float, odd chunks and the refusal edges")
{
    {
        const std::vector<std::uint8_t> samples { 0, 64, 128, 192, 255 };
        const auto bytes = makePcm8Wav (48000, samples);
        const auto reader = gc::makeWavReader (bytes.data(), bytes.size());
        REQUIRE (reader != nullptr);
        CHECK (reader->bitsPerSample == 8u);
        CHECK (reader->lengthInSamples == 5);
        float out[5] {};
        float* pointers[1] { out };
        REQUIRE (reader->read (pointers, 1, 0, 5));
        CHECK (out[0] == -1.0f);
        CHECK (out[1] == -0.5f);
        CHECK (out[2] == 0.0f);
        CHECK (out[3] == 0.5f);
        CHECK (out[4] == 127.0f / 128.0f);
    }
    {
        const auto bytes = makeExtensibleFloatWav();
        const auto reader = gc::makeWavReader (bytes.data(), bytes.size());
        REQUIRE (reader != nullptr);
        CHECK (reader->bitsPerSample == 32u);
        CHECK (reader->numChannels == 1u);
        CHECK (reader->lengthInSamples == 2);
        float out[2] {};
        float* pointers[1] { out };
        REQUIRE (reader->read (pointers, 1, 0, 2));
        CHECK (out[0] == 0.25f);
        CHECK (out[1] == -0.5f);
    }
    {
        // A junk chunk with an odd length before the data chunk (padded to even).
        auto bytes = makeWavBytes (1, 48000, 4);
        const char junk[14] { 'J', 'U', 'N', 'K', 5, 0, 0, 0, 1, 2, 3, 4, 5, 0 };
        bytes.insert (bytes.begin() + 36, junk, junk + 14);
        const std::uint32_t riff = static_cast<std::uint32_t> (bytes[4] & 0xFFu)
                                 | (static_cast<std::uint32_t> (bytes[5] & 0xFFu) << 8)
                                 | (static_cast<std::uint32_t> (bytes[6] & 0xFFu) << 16)
                                 | (static_cast<std::uint32_t> (bytes[7] & 0xFFu) << 24);
        const std::uint32_t updated = riff + 14u;
        bytes[4] = static_cast<char> (updated & 0xFFu);
        bytes[5] = static_cast<char> ((updated >> 8) & 0xFFu);
        bytes[6] = static_cast<char> ((updated >> 16) & 0xFFu);
        bytes[7] = static_cast<char> ((updated >> 24) & 0xFFu);
        const auto reader = gc::makeWavReader (bytes.data(), bytes.size());
        REQUIRE (reader != nullptr);
        CHECK (reader->lengthInSamples == 4);
    }
    {
        // Story 49: an under-reported RIFF size (metadata chunks appended after
        // the size was patched - the F9 pack blobs): the data chunk is still
        // found and the reader decodes the declared length.
        auto bytes = makeWavBytes (1, 48000, 4);
        const char meta[12] { 'm', 'e', 't', 'a', 4, 0, 0, 0, 1, 2, 3, 4 };
        bytes.insert (bytes.begin() + 36, meta, meta + 12);   // RIFF length NOT updated
        const auto reader = gc::makeWavReader (bytes.data(), bytes.size());
        REQUIRE (reader != nullptr);
        CHECK (reader->lengthInSamples == 4);
    }
    {
        auto bytes = makeWavBytes (1, 48000, 4);
        bytes.resize (bytes.size() - 2);   // data declares more bytes than present
        const auto reader = gc::makeWavReader (bytes.data(), bytes.size());
        REQUIRE (reader != nullptr);
        CHECK (reader->lengthInSamples == 0);
    }
    {
        std::vector<char> rf64 { 'R', 'F', '6', '4', 0, 0, 0, 0, 'W', 'A', 'V', 'E' };
        pushU32 (rf64, 36u);
        CHECK (gc::makeWavReader (rf64.data(), rf64.size()) == nullptr);
    }
    {
        auto bytes = makeWavBytes (1, 48000, 4);
        bytes[20] = 2;   // format tag = ADPCM, not PCM or float
        bytes[21] = 0;
        CHECK (gc::makeWavReader (bytes.data(), bytes.size()) == nullptr);
    }
    {
        auto bytes = makeExtensibleFloatWav();
        bytes[20 + 24] = 0;   // corrupt the extensible sub-format GUID
        CHECK (gc::makeWavReader (bytes.data(), bytes.size()) == nullptr);
    }
}

TEST_CASE ("story 44: AIFF reader handles AIFF-C compression types and the refusal edges")
{
    {
        std::vector<char> data;
        pushU16 (data, 0x4000u);   // +0.5
        pushU16 (data, 0xC000u);   // -0.5
        const auto bytes = makeAifcBytes ("sowt", 1, 16, data);
        const auto reader = gc::makeAiffReader (bytes.data(), bytes.size());
        REQUIRE (reader != nullptr);
        CHECK (reader->lengthInSamples == 2);
        float out[2] {};
        float* pointers[1] { out };
        REQUIRE (reader->read (pointers, 1, 0, 2));
        CHECK (out[0] == 0.5f);
        CHECK (out[1] == -0.5f);
    }
    {
        std::vector<char> data;
        pushU32Be (data, 0x3E800000u);   // 0.25f
        pushU32Be (data, 0xBF000000u);   // -0.5f
        const auto bytes = makeAifcBytes ("fl32", 1, 32, data);
        const auto reader = gc::makeAiffReader (bytes.data(), bytes.size());
        REQUIRE (reader != nullptr);
        CHECK (reader->bitsPerSample == 32u);
        float out[2] {};
        float* pointers[1] { out };
        REQUIRE (reader->read (pointers, 1, 0, 2));
        CHECK (out[0] == 0.25f);
        CHECK (out[1] == -0.5f);
    }
    {
        std::vector<char> data;
        const double first = 0.25, second = -0.5;
        std::uint64_t raw = 0;
        std::memcpy (&raw, &first, 8);
        for (int shift = 56; shift >= 0; shift -= 8)
            data.push_back (static_cast<char> ((raw >> shift) & 0xFFu));
        std::memcpy (&raw, &second, 8);
        for (int shift = 56; shift >= 0; shift -= 8)
            data.push_back (static_cast<char> ((raw >> shift) & 0xFFu));
        const auto bytes = makeAifcBytes ("fl64", 1, 64, data);
        const auto reader = gc::makeAiffReader (bytes.data(), bytes.size());
        REQUIRE (reader != nullptr);
        CHECK (reader->bitsPerSample == 64u);
        float out[2] {};
        float* pointers[1] { out };
        REQUIRE (reader->read (pointers, 1, 0, 2));
        CHECK (out[0] == 0.25f);
        CHECK (out[1] == -0.5f);
    }
    {
        std::vector<char> data;
        pushU16Be (data, 0x4000u);
        auto bytes = makeAifcBytes (nullptr, 1, 16, data);
        bytes[28] = static_cast<char> (bytes[28] | 0x80);   // 80-bit rate sign bit set
        CHECK (gc::makeAiffReader (bytes.data(), bytes.size()) == nullptr);
    }
    {
        std::vector<char> data;
        pushU16Be (data, 0x4000u);
        const auto bytes = makeAifcBytes ("ima4", 1, 16, data);
        CHECK (gc::makeAiffReader (bytes.data(), bytes.size()) == nullptr);
    }
    {
        // COMM with no SSND: valid parse but zero length (the guard refuses it).
        std::vector<char> bytes;
        bytes.insert (bytes.end(), { 'F', 'O', 'R', 'M' });
        pushU32Be (bytes, 4u + 8u + 18u);
        bytes.insert (bytes.end(), { 'A', 'I', 'F', 'F' });
        bytes.insert (bytes.end(), { 'C', 'O', 'M', 'M' });
        pushU32Be (bytes, 18u);
        pushU16Be (bytes, 1u);
        pushU32Be (bytes, 10u);
        pushU16Be (bytes, 16u);
        pushExtended80 (bytes, 44100.0);
        const auto reader = gc::makeAiffReader (bytes.data(), bytes.size());
        REQUIRE (reader != nullptr);
        CHECK (reader->lengthInSamples == 0);
    }
}

TEST_CASE ("story 44: MP3 reader skips a leading ID3 tag and reports the recorded shape")
{
    auto bytes = makeMp3Bytes (2);
    const char id3[10] { 'I', 'D', '3', 3, 0, 0, 0, 0, 0, 10 };
    bytes.insert (bytes.begin(), id3, id3 + 10);
    const auto reader = gc::makeMp3Reader (bytes.data(), bytes.size());
    REQUIRE (reader != nullptr);
    CHECK (reader->numChannels == 1u);
    CHECK (reader->sampleRate == 44100.0);
    CHECK (reader->bitsPerSample == 32u);
    CHECK (reader->lengthInSamples == 2304);
}

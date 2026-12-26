#pragma once

#include <juce_core/juce_core.h>

#include <cstdint>
#include <memory>
#include <vector>

#include "io/PortStatus.h"
#include "base/String.h"

namespace juce { class AudioFormatReader; }

namespace gc::core::project
{
// Story 5 extraction: the importer's bounded defensive decode guards
// (Importer::decodeBounded internals — the pinned wav/aiff/mp3 probe order,
// the channel cap, the decode-length budget, the truncation guard, and the
// non-positive-rate refusal) live here ONCE so the engine's sample-pool
// hydration reuses the exact same machinery without weakening a single guard.
// The extraction is behaviour-preserving for the importer: it validated and
// discarded the PCM; the pool validates and keeps it.
//
// The guards (unchanged, and shared by every consumer):
//   * reader probes try wav, then aiff, then mp3 — a fresh memory stream per
//     probe, because a failed reader may consume or overread the stream;
//   * length must be positive and within the decode budget;
//   * channel count must be 1..kMaxImportChannels, checked BEFORE any buffer is
//     sized (a hostile channel count is a visible refusal, never a gigabyte
//     allocation);
//   * the non-MP3 truncation guard: a container whose header claims more payload
//     bytes than the file holds is refused (JUCE's PCM readers zero-fill reads
//     past the end of a truncated stream); MP3 is exempt — its length comes from
//     the frames actually present, not a header claim;
//   * a non-positive source rate is refused.
//
// The caller still owns the read itself (chunked walk for the importer, decode
// for the pool) — this layer stops at "the bytes decode, with these bounds".
struct GuardedReader
{
    std::unique_ptr<juce::AudioFormatReader> reader;  // valid when openGuardedReader succeeded
    const char* formatName = nullptr;                 // "wav" | "aiff" | "mp3" (pinned probe order)
    int channels = 0;
    std::int64_t lengthSamples = 0;
    double sampleRate = 0.0;

    // Defined out-of-line in GuardedDecode.cpp so includers of this header need
    // no juce_audio_formats dependency (the reader type stays incomplete here).
    ~GuardedReader();
    GuardedReader() = default;
    GuardedReader (GuardedReader&& other) noexcept;
    GuardedReader& operator= (GuardedReader&& other) noexcept;
};

// Validates `bytes` through the shared guards. On success, `out.reader` is a
// positioned-at-zero reader and the metadata fields are filled. On failure the
// reason names the refusing guard — visible, never silent.
[[nodiscard]] io::PortStatus openGuardedReader (const std::vector<char>& bytes,
                                                std::int64_t maxDecodedSamples,
                                                GuardedReader& out,
                                                gc::String& outReason);
} // namespace gc::core::project

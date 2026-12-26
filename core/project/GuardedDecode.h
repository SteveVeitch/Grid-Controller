#pragma once

#include <cstdint>
#include <memory>
#include <vector>

#include "io/PortStatus.h"
#include "base/String.h"
#include "project/audio/AudioReader.h"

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
// Story 44 (Epic 3): the readers behind this are the project's own WAV / AIFF
// readers and minimp3 (project/audio/), so the core links no toolkit module.
//
// The guards (unchanged, and shared by every consumer):
//   * reader probes try wav, then aiff, then mp3 — a fresh reader per probe,
//     because a failed reader may have consumed or overread its input;
//   * length must be positive and within the decode budget;
//   * channel count must be 1..kMaxImportChannels, checked BEFORE any buffer is
//     sized (a hostile channel count is a visible refusal, never a gigabyte
//     allocation);
//   * the non-MP3 truncation guard: a container whose header claims more payload
//     bytes than the file holds is refused (PCM readers zero-fill reads past
//     the end of a truncated stream); MP3 is exempt — its length comes from
//     the frames actually present, not a header claim;
//   * a non-positive source rate is refused.
//
// The caller still owns the read itself (chunked walk for the importer, decode
// for the pool) — this layer stops at "the bytes decode, with these bounds".
//
// The reader borrows `bytes`: the vector passed to openGuardedReader must stay
// alive (and unmodified) while the GuardedReader is in use.
struct GuardedReader
{
    std::unique_ptr<gc::AudioReader> reader;   // valid when openGuardedReader succeeded
    const char* formatName = nullptr;          // "wav" | "aiff" | "mp3" (pinned probe order)
    int channels = 0;
    std::int64_t lengthSamples = 0;
    double sampleRate = 0.0;

    GuardedReader() = default;
    ~GuardedReader() = default;
    GuardedReader (GuardedReader&&) noexcept = default;
    GuardedReader& operator= (GuardedReader&&) noexcept = default;
};

// Validates `bytes` through the shared guards. On success, `out.reader` is a
// positioned-at-zero reader and the metadata fields are filled. On failure the
// reason names the refusing guard — visible, never silent.
[[nodiscard]] io::PortStatus openGuardedReader (const std::vector<char>& bytes,
                                                std::int64_t maxDecodedSamples,
                                                GuardedReader& out,
                                                gc::String& outReason);
} // namespace gc::core::project

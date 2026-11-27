#pragma once

#include <cstddef>
#include <cstdint>

namespace gc::core
{
// AD-8: every budget constant is defined exactly once, here, and is identical for
// both targets — the Windows test bed is compiled to the same ceilings as the
// device, so a test-bed pass predicts device behaviour.

inline constexpr double      kDefaultSampleRateHz = 48000.0;  // AD-8 default rate; nothing above 48 kHz in v1
inline constexpr int         kMinBufferFrames     = 128;      // AD-13 latency envelope
inline constexpr int         kMaxBufferFrames     = 256;
inline constexpr int         kMaxVoices           = 64;
inline constexpr int         kMaxVoicesPerProgram = 32;
inline constexpr int         kMaxTracks           = 8;
inline constexpr int         kMaxInsertsPerTrack  = 4;
inline constexpr int         kMaxMasterInserts    = 2;
inline constexpr int         kMaxSendBuses        = 4;
inline constexpr std::size_t kSamplePoolBytes     = std::size_t { 512 } * 1024u * 1024u;

// Story 1: the deterministic test tone (the first sound).
inline constexpr double kTestToneFrequencyHz = 440.0;
inline constexpr float  kTestToneAmplitude   = 0.2f;

// Story 3: project container, undo and autosave.
inline constexpr int         kMaxUndoDepth           = 100;  // AD-10: bounded multi-level stack of inverse diffs
inline constexpr int         kAutosaveIntervalSeconds = 30;  // AD-17 autosave policy interval (owner-renegotiable)
inline constexpr std::size_t kMaxContainerBytes      = std::size_t { 64 } * 1024u * 1024u; // load guard: refuse absurd files with a visible reason

// Story 4: sample import budgets (AD-8 — defined once, identical for both
// targets). The importer reads the source fully into memory (the file port has
// no streaming read until the audio-track stories), so kMaxImportBytes also
// bounds the importer's peak RAM; kMaxDecodedSamples bounds how long a file the
// bounded defensive decode will walk (validation) and the audition will hold as
// PCM. Both refusals surface the numbers, never a silent truncation.
inline constexpr std::size_t  kMaxImportBytes     = std::size_t { 256 } * 1024u * 1024u; // 256 MiB of source bytes
inline constexpr std::int64_t kMaxDecodedSamples  = std::int64_t { 48000 } * 60 * 30;    // 30 minutes at the project rate, per channel
inline constexpr int          kMaxImportChannels  = 2;                                   // the app is mono/stereo end to end — refuse more

// Story 5: the engine (AD-8 — defined once, identical for both targets).
inline constexpr int          kMaxSamplePoolEntries      = 256;   // hydrated blob entries the pool's fixed table reserves (hydration itself is on-demand, AD-5)
inline constexpr int          kMaxVelocity               = 127;   // velocity convention (spine consistency table); voice gain = velocity / kMaxVelocity, linear, documented once
inline constexpr int          kEngineSubBlockFrames      = 256;   // the RT callback renders in fixed sub-blocks of this many frames, so output is bit-identical whatever the device grant (AD-7)
inline constexpr int          kMetronomeClickLengthSamples = 240; // 5 ms at 48 kHz; the preallocated click voice, outside the 64-voice user budget (AD-5)
inline constexpr int          kMetronomeBeatsPerBar      = 4;     // the click's accent cycle (downbeat = beat k with k % kMetronomeBeatsPerBar == 0)
inline constexpr float        kMetronomeClickAccentGain  = 0.50f; // downbeat click peak
inline constexpr float        kMetronomeClickBeatGain    = 0.35f; // off-beat click peak
inline constexpr float        kSendReturnGain            = 1.0f;  // send-bus returns sum to master at unity (return level is a later story's refinement)
} // namespace gc::core

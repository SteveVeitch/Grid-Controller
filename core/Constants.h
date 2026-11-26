#pragma once

#include <cstddef>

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
} // namespace gc::core

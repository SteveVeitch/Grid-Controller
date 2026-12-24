#pragma once

#include <cstdint>
#include <limits>

#include "project/ProjectDoc.h"

namespace gc::core::engine
{
// Engine-internal helpers shared by Engine.cpp and EngineApply.cpp (story 26.4,
// Epic 1 retro A11). They were the Engine.cpp translation unit's anonymous
// helpers before the applyCommand bodies moved into EngineApply.cpp; each body
// is unchanged.

// AD-22: locate targets are bounded on both ends so the anchored playhead
// arithmetic (anchor deltas and the beat-grid numerators) can never overflow
// int64. INT64_MAX / 4 samples ~ 190,000 session-hours at 48 kHz.
inline constexpr std::int64_t kMaxLocateSamples = std::numeric_limits<std::int64_t>::max() / 4;

// The pending change's source codes: a live command, an engine-internal
// follow fire, or the arrangement walk (playback-sourced events are never
// re-captured, D3).
inline constexpr int kClipSourceArrangement = 0;
inline constexpr int kClipSourceFollow      = 1;
inline constexpr int kClipSourceLive        = 2;

// The doc's clip by id (nullptr = none).
[[nodiscard]] inline const gc::core::project::Clip* findClipById (const gc::core::project::ProjectDoc& doc,
                                                                 std::int64_t clipId)
{
    for (const auto& clip : doc.clips)
        if (clip.id == clipId)
            return &clip;
    return nullptr;
}
} // namespace gc::core::engine

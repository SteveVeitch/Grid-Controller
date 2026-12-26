// Story 43 (Epic 3): the project's own JSON reader/writer, replacing the
// toolkit's JSON. The writer's bytes reproduce the story-40 JSON fixtures
// (tests/fixtures/epic3/json/) exactly; the reader refuses malformed input
// rather than repairing it (D43-b).
#pragma once

#include "base/String.h"
#include "base/Variant.h"

namespace gc
{
namespace Json
{
// Parses a JSON object or array. Any malformed input, trailing content, a
// non-integer number, an unknown escape or an empty/duplicate key is refused:
// the void-var overload returns a void var (indistinguishable from a refused
// top-level "null", which is itself refused); the out-parameter overload
// reports the refusal text.
[[nodiscard]] var parse (const gc::String& text);
[[nodiscard]] bool parse (const gc::String& text, var& outResult, gc::String& outError);

// Serialises a var: oneLine = true writes the single-line form (", " and
// ": " spacing), false the two-space indented form. Line endings are always
// CRLF on every target, matching the recorded fixtures.
[[nodiscard]] gc::String toString (const var& value, bool oneLine = true);
} // namespace Json
} // namespace gc

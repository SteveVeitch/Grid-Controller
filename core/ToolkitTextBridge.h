// Story 42 (Epic 3): transitional text bridge between gc::String and the
// toolkit's string type, for the types stories 43-44 replace (var, JSON, XML,
// SHA256, streams) and toolkit file I/O that stories 48-49 replace.
// Story 44 deletes this header together with the last var/JSON/SHA256 use.
#pragma once

#include <juce_core/juce_core.h>

#include "base/String.h"

namespace gc
{
[[nodiscard]] inline juce::String toolkitText (const String& text)
{
    return juce::String::fromUTF8 (text.toRawUTF8(), text.getNumBytesAsUTF8());
}

[[nodiscard]] inline String fromToolkitText (const juce::String& text)
{
    return String (std::string (text.toRawUTF8(), static_cast<std::size_t> (text.getNumBytesAsUTF8())));
}
} // namespace gc

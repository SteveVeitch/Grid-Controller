// Story 42 (Epic 3): transitional text bridge between gc::String and the
// toolkit's string type, for the types story 44 replaces (audio readers,
// SHA256, audio format types) and toolkit file I/O that stories 48-49 replace.
// Story 44 deletes the core part; the shells/tests keep the file-path helpers
// until stories 48-49.
#pragma once

#include <juce_core/juce_core.h>

#include "base/String.h"

namespace gc
{
// Alias used where a toolkit virtual signature must be spelled without the
// toolkit class token (the JUCEApplication overrides in the Android shell).
using ToolkitString = juce::String;
using ToolkitTime = juce::Time;

[[nodiscard]] inline juce::String toolkitText (const String& text)
{
    return juce::String::fromUTF8 (text.toRawUTF8(), text.getNumBytesAsUTF8());
}

[[nodiscard]] inline juce::String toolkitText (const juce::String& text)
{
    return text;
}

[[nodiscard]] inline juce::String toolkitText (const char* text)
{
    return juce::String (text);
}

[[nodiscard]] inline String fromToolkitText (const juce::String& text)
{
    return String (std::string (text.toRawUTF8(), static_cast<std::size_t> (text.getNumBytesAsUTF8())));
}

// Transitional file-path boundary helpers for the shells and tests that still
// use the toolkit's File type (stories 48-49 replace them).
[[nodiscard]] inline juce::File toolkitFile()
{
    return juce::File();
}

[[nodiscard]] inline juce::File toolkitFile (const juce::File& file)
{
    return file;
}

[[nodiscard]] inline juce::File toolkitFile (const String& path)
{
    return juce::File (toolkitText (path));
}

[[nodiscard]] inline juce::File toolkitFile (const char* path)
{
    return juce::File (path);
}

[[nodiscard]] inline juce::File toolkitFile (const juce::String& path)
{
    return juce::File (path);
}

[[nodiscard]] inline String toolkitFullPath (const juce::File& file)
{
    return fromToolkitText (file.getFullPathName());
}
} // namespace gc

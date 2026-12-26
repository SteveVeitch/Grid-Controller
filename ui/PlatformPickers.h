// Story 48 (Epic 3 P4): the platform pickers' interface (D48-b).
// The Windows shell implements it over the COM item dialogs; the Android shell
// implements the same interface over SAF intents (story 49). Every picker is
// callback-based and calls `done` exactly once on the UI thread; a cancelled
// picker returns an empty path or an empty array. The save pickers ask the OS
// to confirm an overwrite before returning a path.
#pragma once

#include "base/String.h"
#include "base/StringArray.h"

#include <functional>

namespace gc::ui
{
class PlatformPickers
{
public:
    using PathDone = std::function<void (const gc::String& logicalPath)>;
    using PathsDone = std::function<void (const gc::StringArray& logicalPaths)>;

    virtual ~PlatformPickers() = default;

    // 1. Audio files, kit-pack folders and .xpa archives, several at once.
    virtual void pickImportPaths (PathsDone done) = 0;
    // 2. One folder for the stems export.
    virtual void pickStemsFolder (PathDone done) = 0;
    // 3. A save path for the mix export; the OS asks before an overwrite.
    virtual void pickMixExportPath (PathDone done) = 0;
    // 4. A save path for a pattern file; suggested "<name>.gcpat"; overwrite prompt.
    virtual void pickPatternExportPath (const gc::String& suggestedFileName, PathDone done) = 0;
    // 5. One .gcpat or .gcpat.json file.
    virtual void pickPatternImportPath (PathDone done) = 0;

    // Titles, filters and initial names (the wording the dialogs used before).
    static const char* importTitle() { return "Import samples or a kit pack"; }
    static const char* stemsFolderTitle() { return "Choose the stems' folder"; }
    static const char* mixExportTitle() { return "Export the mix"; }
    static const char* patternExportTitle() { return "Export pattern file"; }
    static const char* patternImportTitle() { return "Import pattern file"; }
    static const char* importFilter() { return "*.wav;*.aif;*.aiff;*.mp3;*.xpa"; }
    static const char* mixExportFilter() { return "*.wav"; }
    static const char* patternExportFilter() { return "*.gcpat"; }
    static const char* patternImportFilter() { return "*.gcpat;*.gcpat.json"; }
    static const char* mixExportFileName() { return "mixdown.wav"; }
    static const char* stemsFolderName() { return "stems"; }
};

// "*.a;*.b" -> {"*.a", "*.b"} (whitespace trimmed, empty specs skipped).
[[nodiscard]] inline gc::StringArray splitFilterPatterns (const gc::String& filter)
{
    gc::StringArray out;
    const char* text = filter.toRawUTF8();
    const int length = filter.getNumBytesAsUTF8();
    int start = 0;
    for (int i = 0; i <= length; ++i)
    {
        if (i == length || text[i] == ';')
        {
            const gc::String part = gc::String (text + start, i - start).trim();
            if (part.isNotEmpty())
                out.add (part);
            start = i + 1;
        }
    }
    return out;
}

// The manual's suffix rule: a chosen save path without the suffix gets it.
[[nodiscard]] inline gc::String withSuffixIfMissing (const gc::String& path, const gc::String& suffix)
{
    if (path.isEmpty() || path.endsWithIgnoreCase (suffix))
        return path;
    return path + suffix;
}
} // namespace gc::ui

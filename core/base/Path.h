// Story 42 (Epic 3): lexical path text, replacing the path-only uses of
// juce::File in core and ui. Pure string joining - no file I/O (AD-11).
// Windows rules are pinned by tests/fixtures/epic3/text/paths.tsv; POSIX rules
// by the unit tests.
#pragma once

#include "base/String.h"

namespace gc
{
class Path
{
public:
    Path() = default;
    Path (const String& path) : path_ (path) {}
    Path (const char* path) : path_ (path) {}

    [[nodiscard]] Path getChildFile (const String& relativeOrAbsolutePath) const;
    [[nodiscard]] Path getSiblingFile (const String& fileName) const;
    [[nodiscard]] Path getParentDirectory() const;
    [[nodiscard]] String getFullPathName() const;
    [[nodiscard]] String getFileName() const;
    [[nodiscard]] String getFileNameWithoutExtension() const;
    [[nodiscard]] String getFileExtension() const;

    static String getSeparatorString();
    static char getSeparatorChar();
    static bool isAbsolutePath (const String& path);

    bool operator== (const Path& other) const { return normalized().equalsIgnoreCase (other.normalized()); }
    bool operator!= (const Path& other) const { return ! (*this == other); }

private:
    [[nodiscard]] String normalized() const;

    String path_;
};
} // namespace gc

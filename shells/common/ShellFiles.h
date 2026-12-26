// Story 48 (Epic 3 P4): small shell-side filesystem helpers (blueprint 1.5).
// Header-only over std::filesystem with UTF-8 gc::String paths; the shell owns
// directory creation, tree removal and the smoke-test file reads (AD-11: the
// core's file port has no mkdir and never removes trees).
#pragma once

#include "base/String.h"
#include "base/Path.h"

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <system_error>
#include <vector>

namespace gc::shell
{
[[nodiscard]] inline std::filesystem::path toFsPath (const gc::String& path)
{
    const std::u8string u8 (reinterpret_cast<const char8_t*> (path.toRawUTF8()),
                            static_cast<std::size_t> (path.getNumBytesAsUTF8()));
    return std::filesystem::path (u8);
}

[[nodiscard]] inline gc::String fromFsPath (const std::filesystem::path& path)
{
    const std::u8string u8 = path.u8string();
    return gc::String (reinterpret_cast<const char*> (u8.data()), static_cast<int> (u8.size()));
}

// Pure lexical join (no I/O), the child-path rule of the old shell helper.
[[nodiscard]] inline gc::String joinPath (const gc::String& parent, const gc::String& child)
{
    return gc::Path (parent).getChildFile (child).getFullPathName();
}

// True when the directory exists afterwards.
[[nodiscard]] inline bool createDirectories (const gc::String& path)
{
    std::error_code error;
    std::filesystem::create_directories (toFsPath (path), error);
    return std::filesystem::is_directory (toFsPath (path), error);
}

inline bool removeTree (const gc::String& path)
{
    std::error_code error;
    std::filesystem::remove_all (toFsPath (path), error);
    return ! error;
}

[[nodiscard]] inline bool fileExists (const gc::String& path)
{
    std::error_code error;
    return std::filesystem::is_regular_file (toFsPath (path), error);
}

// The file's size in bytes, or -1 when it is absent.
[[nodiscard]] inline std::int64_t fileSizeIfExists (const gc::String& path)
{
    std::error_code error;
    const auto size = std::filesystem::file_size (toFsPath (path), error);
    if (error)
        return -1;
    return static_cast<std::int64_t> (size);
}

// Replaces the destination (create-or-overwrite).
[[nodiscard]] inline bool copyFile (const gc::String& from, const gc::String& to)
{
    std::error_code error;
    std::filesystem::copy_file (toFsPath (from), toFsPath (to),
                                std::filesystem::copy_options::overwrite_existing, error);
    return ! error;
}

[[nodiscard]] inline bool readFileBytes (const gc::String& path, std::vector<char>& outBytes)
{
    std::ifstream file (toFsPath (path), std::ios::binary);
    if (! file.is_open())
        return false;
    file.seekg (0, std::ios::end);
    const std::streamoff size = file.tellg();
    file.seekg (0, std::ios::beg);
    if (size < 0)
        return false;
    outBytes.resize (static_cast<std::size_t> (size));
    if (size > 0)
        file.read (outBytes.data(), size);
    return static_cast<std::streamoff> (file.gcount()) == size;
}
} // namespace gc::shell

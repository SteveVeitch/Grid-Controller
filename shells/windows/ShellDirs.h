// Story 48 (Epic 3 P4): the Windows shell's known folders (the old toolkit
// special locations, replaced by the Win32/shell APIs).
#pragma once

#ifndef NOMINMAX
    #define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
    #define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <shlobj.h>

#include "base/String.h"

#include <string>
#include <cwchar>

namespace gc::shell::windows
{
namespace details
{
[[nodiscard]] inline gc::String wideToUtf8 (const wchar_t* wide, int length)
{
    if (wide == nullptr || length <= 0)
        return {};
    const int size = WideCharToMultiByte (CP_UTF8, 0, wide, length, nullptr, 0, nullptr, nullptr);
    if (size <= 0)
        return {};
    std::string result (static_cast<std::size_t> (size), '\0');
    WideCharToMultiByte (CP_UTF8, 0, wide, length, result.data(), size, nullptr, nullptr);
    return gc::String (result);
}

[[nodiscard]] inline gc::String knownFolder (REFKNOWNFOLDERID id)
{
    PWSTR path = nullptr;
    if (FAILED (SHGetKnownFolderPath (id, 0, nullptr, &path)) || path == nullptr)
        return {};
    gc::String result = wideToUtf8 (path, static_cast<int> (std::wcslen (path)));
    CoTaskMemFree (path);
    return result;
}
} // namespace details

[[nodiscard]] inline gc::String tempDirectory()
{
    wchar_t buffer[MAX_PATH + 1] = {};
    const DWORD length = GetTempPathW (MAX_PATH, buffer);
    if (length == 0 || length > MAX_PATH)
        return {};
    gc::String path = details::wideToUtf8 (buffer, static_cast<int> (length));
    while (path.length() > 3 && (path.endsWithChar ('\\') || path.endsWithChar ('/')))
        path = path.dropLastCharacters (1);
    return path;
}

[[nodiscard]] inline gc::String userHomeDirectory()
{
    return details::knownFolder (FOLDERID_Profile);
}

[[nodiscard]] inline gc::String userApplicationDataDirectory()
{
    return details::knownFolder (FOLDERID_RoamingAppData);
}
} // namespace gc::shell::windows

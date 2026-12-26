#include "Win32Keyboard.h"

#ifndef NOMINMAX
    #define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
    #define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

namespace gc::shell::windows
{
namespace
{
gc::String encodeUtf8 (std::uint32_t codepoint)
{
    char utf8[5] = {};
    int length = 0;
    if (codepoint < 0x80u)
    {
        utf8[0] = static_cast<char> (codepoint);
        length = 1;
    }
    else if (codepoint < 0x800u)
    {
        utf8[0] = static_cast<char> (0xC0u | (codepoint >> 6));
        utf8[1] = static_cast<char> (0x80u | (codepoint & 0x3Fu));
        length = 2;
    }
    else if (codepoint < 0x10000u)
    {
        utf8[0] = static_cast<char> (0xE0u | (codepoint >> 12));
        utf8[1] = static_cast<char> (0x80u | ((codepoint >> 6) & 0x3Fu));
        utf8[2] = static_cast<char> (0x80u | (codepoint & 0x3Fu));
        length = 3;
    }
    else
    {
        utf8[0] = static_cast<char> (0xF0u | (codepoint >> 18));
        utf8[1] = static_cast<char> (0x80u | ((codepoint >> 12) & 0x3Fu));
        utf8[2] = static_cast<char> (0x80u | ((codepoint >> 6) & 0x3Fu));
        utf8[3] = static_cast<char> (0x80u | (codepoint & 0x3Fu));
        length = 4;
    }
    utf8[length] = '\0';
    return gc::String (utf8, length);
}
} // namespace

gc::String utf16UnitToText (std::uint32_t unit, std::uint32_t& pendingHighSurrogate)
{
    if (unit >= 0xD800u && unit <= 0xDBFFu)
    {
        pendingHighSurrogate = unit;
        return {};
    }

    if (unit >= 0xDC00u && unit <= 0xDFFFu)
    {
        if (pendingHighSurrogate == 0)
            return {};
        const std::uint32_t high = pendingHighSurrogate;
        pendingHighSurrogate = 0;
        const std::uint32_t codepoint = 0x10000u + ((high - 0xD800u) << 10) + (unit - 0xDC00u);
        return encodeUtf8 (codepoint);
    }

    pendingHighSurrogate = 0;
    if (unit < 0x20u || unit == 0x7Fu)
        return {};
    return encodeUtf8 (unit);
}

bool navigationKeyFor (std::uint32_t virtualKey, gc::Key& outKey)
{
    switch (virtualKey)
    {
        case VK_BACK:   outKey = gc::Key::backspace; return true;
        case VK_DELETE: outKey = gc::Key::del; return true;
        case VK_LEFT:   outKey = gc::Key::left; return true;
        case VK_RIGHT:  outKey = gc::Key::right; return true;
        case VK_HOME:   outKey = gc::Key::home; return true;
        case VK_END:    outKey = gc::Key::end; return true;
        case VK_RETURN: outKey = gc::Key::enter; return true;
        case VK_ESCAPE: outKey = gc::Key::escape; return true;
        case VK_TAB:    outKey = gc::Key::tab; return true;
        default:        return false;
    }
}
} // namespace gc::shell::windows

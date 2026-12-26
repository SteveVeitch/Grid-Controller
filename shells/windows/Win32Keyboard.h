// Story 48 (Epic 3 P4, D48-e): the Windows host's keyboard text and
// navigation-key mapping as pure functions (the headless tests drive them
// directly; Win32Host.cpp calls them from WM_CHAR / WM_KEYDOWN).
#pragma once

#include "base/String.h"
#include "ui/fw/Root.h"

#include <cstdint>

namespace gc::shell::windows
{
// One WM_CHAR UTF-16 code unit -> UTF-8 text for Root::onTextInput. Surrogate
// pairs are joined across calls through pendingHighSurrogate; control
// characters (below 0x20 and 0x7F) are dropped; a lone low surrogate yields
// nothing.
[[nodiscard]] gc::String utf16UnitToText (std::uint32_t unit, std::uint32_t& pendingHighSurrogate);

// The nine navigation keys Root understands (VK_BACK, VK_DELETE, VK_LEFT,
// VK_RIGHT, VK_HOME, VK_END, VK_RETURN, VK_ESCAPE, VK_TAB). Anything else
// returns false and is left to the system.
[[nodiscard]] bool navigationKeyFor (std::uint32_t virtualKey, gc::Key& outKey);
} // namespace gc::shell::windows

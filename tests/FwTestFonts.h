// Story 45 (Epic 3 P3): Windows GDI system-font loader for the ui/fw pixel
// tests. Compiled into gc_ui_tests only (Windows-only).
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace gc
{
namespace test
{
// GDI CreateFontW + GetFontData for the story-41 faces: Verdana, Verdana Bold,
// Lucida Console (mono bold uses Lucida Console too - no bold face file exists).
bool loadWindowsSystemFont (bool monospace, bool bold, std::vector<std::uint8_t>& bytes,
                            int& faceIndex, std::string& descriptor);

// Installs the loader in gc::Font, calls Font::loadSystemFonts(), returns
// Font::systemFontsLoaded().
bool installTestFonts();
} // namespace test
} // namespace gc

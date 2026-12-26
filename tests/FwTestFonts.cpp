// Story 45 (Epic 3 P3): Windows GDI system-font loader for the ui/fw pixel
// tests. The same faces story 41 recorded on this test bed (owner call Q-j).
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include "FwTestFonts.h"
#include "ui/fw/Font.h"

#include <cstddef>

namespace gc
{
namespace test
{
bool loadWindowsSystemFont (bool monospace, bool bold, std::vector<std::uint8_t>& bytes,
                            int& faceIndex, std::string& descriptor)
{
    const wchar_t* faceName = monospace ? L"Lucida Console" : L"Verdana";
    descriptor = monospace ? std::string ("Lucida Console")
                           : (bold ? std::string ("Verdana Bold") : std::string ("Verdana"));
    faceIndex = 0;
    bytes.clear();

    HDC dc = CreateCompatibleDC (nullptr);
    if (dc == nullptr)
    {
        return false;
    }

    HFONT font = CreateFontW (-12, 0, 0, 0, bold ? FW_BOLD : FW_NORMAL,
                              FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                              OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, DEFAULT_QUALITY,
                              DEFAULT_PITCH | FF_DONTCARE, faceName);
    if (font == nullptr)
    {
        DeleteDC (dc);
        return false;
    }

    HGDIOBJ oldFont = SelectObject (dc, font);
    const DWORD size = GetFontData (dc, 0, 0, nullptr, 0);
    bool ok = false;
    if (size != GDI_ERROR && size > 0)
    {
        bytes.resize (static_cast<std::size_t> (size));
        const DWORD read = GetFontData (dc, 0, 0, bytes.data(), size);
        if (read == size)
        {
            ok = true;
        }
        else
        {
            bytes.clear();
        }
    }

    SelectObject (dc, oldFont);
    DeleteObject (font);
    DeleteDC (dc);
    return ok;
}

bool installTestFonts()
{
    Font::setSystemFontLoader ([] (bool monospace, bool bold,
                                   std::vector<std::uint8_t>& bytes,
                                   int& faceIndex, std::string& descriptor)
    {
        return gc::test::loadWindowsSystemFont (monospace, bold, bytes, faceIndex, descriptor);
    });
    Font::loadSystemFonts();
    return Font::systemFontsLoaded();
}
} // namespace test
} // namespace gc

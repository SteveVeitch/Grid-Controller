// Story 45 (Epic 3 P3): the font value type and the system-font load policy
// (D45-b, D45-c). Font bytes come from the shell through setSystemFontLoader;
// no font file ships with the app.
#pragma once

#include "base/String.h"

#include <cstdint>
#include <functional>
#include <vector>

namespace gc
{
class Font
{
public:
    enum class Style
    {
        plain,
        bold
    };

    // Story 47: the old toolkit named the styles on Font directly.
    static constexpr Style plain = Style::plain;
    static constexpr Style bold = Style::bold;

    enum FaceId
    {
        sansPlain = 0,
        sansBold = 1,
        monoPlain = 2,
        monoBold = 3
    };

    using FontFileLoader = std::function<bool (bool monospace, bool bold,
                                               std::vector<std::uint8_t>& bytes,
                                               int& faceIndex,
                                               std::string& descriptor)>;

    Font() noexcept;
    Font (float height, Style style = Style::plain) noexcept;
    Font (const String& family, float height, Style style) noexcept;

    float getHeight() const noexcept { return height; }
    Style getStyle() const noexcept { return style; }
    bool isMonospace() const noexcept { return monospace; }

    Font withStyle (Style newStyle) const noexcept;
    Font boldened() const noexcept { return withStyle (Style::bold); }

    // Logical pixels at scale 1; whole pixels (ceiling) for getStringWidthInt.
    float getStringWidth (const String& text) const noexcept;
    int getStringWidthInt (const String& text) const noexcept;

    // Pixel ascent/descent at scale 1; getAscent() + getDescent() == roundHalfUp(height).
    float getAscent() const noexcept;
    float getDescent() const noexcept;

    bool operator== (const Font& other) const noexcept;
    bool operator!= (const Font& other) const noexcept { return ! (*this == other); }

    static String getDefaultSansSerifFontName();
    static String getDefaultMonospacedFontName();

    static void setSystemFontLoader (FontFileLoader loader);
    static bool loadSystemFonts();
    static bool systemFontsLoaded() noexcept;
    static String loadReport();
    static void unloadSystemFonts() noexcept;

private:
    int pairId() const noexcept;

    float height = 14.0f;
    Style style = Style::plain;
    bool monospace = false;
};

// Helpers used by Graphics.
int faceIdForFont (const Font& font) noexcept; // resolved face, or -1 when none loaded
int pixelHeightForFont (const Font& font, float scale) noexcept;
float widthForFontAtScale (const Font& font, const String& text, float scale) noexcept;
int ascentPxForFont (const Font& font, int pixelHeight) noexcept;
int descentPxForFont (const Font& font, int pixelHeight) noexcept;
}

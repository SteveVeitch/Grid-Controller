// Story 45 (Epic 3 P3): font load policy and measurement helpers.
#include "ui/fw/Font.h"

#include "ui/fw/TextCache.h"

#include <cmath>
#include <string>

namespace gc
{
namespace
{
struct FontState
{
    Font::FontFileLoader loader;
    bool loaded = false;
    int resolved[4] = { -1, -1, -1, -1 };
    bool direct[4] = { false, false, false, false };
    std::string source[4];
};

FontState& state() noexcept
{
    static FontState s;
    return s;
}

int roundHalfUpInt (float value) noexcept
{
    return static_cast<int> (std::floor (value + 0.5f));
}

int pairIndex (bool monospace, Font::Style style) noexcept
{
    const int base = monospace ? Font::monoPlain : Font::sansPlain;
    return base + (style == Font::Style::bold ? 1 : 0);
}

void appendLine (std::string& report, const std::string& line)
{
    if (! report.empty())
    {
        report += '\n';
    }
    report += line;
}

const char* pairName (int id)
{
    switch (id)
    {
        case Font::sansPlain: return "sans plain";
        case Font::sansBold: return "sans bold";
        case Font::monoPlain: return "mono plain";
        default: return "mono bold";
    }
}
} // namespace

Font::Font() noexcept = default;

Font::Font (float newHeight, Style newStyle) noexcept
    : height (newHeight), style (newStyle), monospace (false)
{
}

Font::Font (const String& family, float newHeight, Style newStyle) noexcept
    : height (newHeight), style (newStyle), monospace (family == getDefaultMonospacedFontName())
{
}

int Font::pairId() const noexcept
{
    return pairIndex (monospace, style);
}

Font Font::withStyle (Style newStyle) const noexcept
{
    Font result (*this);
    result.style = newStyle;
    return result;
}

float Font::getStringWidth (const String& text) const noexcept
{
    return widthForFontAtScale (*this, text, 1.0f);
}

int Font::getStringWidthInt (const String& text) const noexcept
{
    const float width = getStringWidth (text);
    if (width <= 0.0f)
    {
        return 0;
    }
    return static_cast<int> (std::ceil (width));
}

float Font::getAscent() const noexcept
{
    return static_cast<float> (ascentPxForFont (*this, pixelHeightForFont (*this, 1.0f)));
}

float Font::getDescent() const noexcept
{
    return static_cast<float> (descentPxForFont (*this, pixelHeightForFont (*this, 1.0f)));
}

bool Font::operator== (const Font& other) const noexcept
{
    return height == other.height && style == other.style && monospace == other.monospace;
}

String Font::getDefaultSansSerifFontName()
{
    return String ("Sans");
}

String Font::getDefaultMonospacedFontName()
{
    return String ("Mono");
}

void Font::setSystemFontLoader (FontFileLoader newLoader)
{
    state().loader = std::move (newLoader);
}

bool Font::loadSystemFonts()
{
    FontState& s = state();
    TextCache::instance().removeAllFaces();

    for (int id = 0; id < 4; ++id)
    {
        s.resolved[id] = -1;
        s.direct[id] = false;
        s.source[id].clear();
    }

    const bool canLoad = static_cast<bool> (s.loader);
    for (int id = 0; id < 4 && canLoad; ++id)
    {
        const bool mono = id == monoPlain || id == monoBold;
        const bool isBold = id == sansBold || id == monoBold;

        std::vector<std::uint8_t> bytes;
        int faceIndex = 0;
        std::string descriptor;
        if (s.loader (mono, isBold, bytes, faceIndex, descriptor))
        {
            if (TextCache::instance().addFace (id, bytes.data(), bytes.size(), faceIndex))
            {
                s.direct[id] = true;
                s.source[id] = descriptor.empty() ? std::string (pairName (id)) : descriptor;
            }
        }
    }

    // Fallback: same face other weight, other face same weight, other face plain.
    for (int id = 0; id < 4; ++id)
    {
        if (s.direct[id])
        {
            s.resolved[id] = id;
            continue;
        }
        const int candidates[3] = { id ^ 1, id ^ 2, monoPlain };
        for (const int candidate : candidates)
        {
            if (candidate != id && s.direct[candidate])
            {
                s.resolved[id] = candidate;
                break;
            }
        }
    }

    s.loaded = true;
    return s.direct[sansPlain] || s.direct[sansBold] || s.direct[monoPlain] || s.direct[monoBold];
}

bool Font::systemFontsLoaded() noexcept
{
    return state().loaded;
}

String Font::loadReport()
{
    const FontState& s = state();
    std::string report;
    for (int id = 0; id < 4; ++id)
    {
        std::string line = pairName (id);
        line += ": ";
        if (s.direct[id])
        {
            line += s.source[id];
        }
        else if (s.resolved[id] >= 0)
        {
            line += "fallback to ";
            line += pairName (s.resolved[id]);
            line += " (";
            line += s.source[s.resolved[id]];
            line += ")";
        }
        else
        {
            line += "unavailable";
        }
        appendLine (report, line);
    }
    return String (report);
}

void Font::unloadSystemFonts() noexcept
{
    FontState& s = state();
    TextCache::instance().removeAllFaces();
    for (int id = 0; id < 4; ++id)
    {
        s.resolved[id] = -1;
        s.direct[id] = false;
        s.source[id].clear();
    }
    s.loaded = false;
}

int faceIdForFont (const Font& font) noexcept
{
    return state().resolved[pairIndex (font.isMonospace(), font.getStyle())];
}

int pixelHeightForFont (const Font& font, float scale) noexcept
{
    if (scale <= 0.0f)
    {
        scale = 1.0f;
    }
    const int pixelHeight = roundHalfUpInt (font.getHeight() * scale);
    return pixelHeight < 1 ? 1 : pixelHeight;
}

float widthForFontAtScale (const Font& font, const String& text, float scale) noexcept
{
    const int faceId = faceIdForFont (font);
    if (faceId < 0)
    {
        return 0.0f;
    }
    return TextCache::instance().measure (faceId, pixelHeightForFont (font, scale), text);
}

int ascentPxForFont (const Font& font, int pixelHeight) noexcept
{
    const int faceId = faceIdForFont (font);
    if (faceId < 0 || pixelHeight <= 0)
    {
        return 0;
    }
    TextCache& cache = TextCache::instance();
    const float scale = cache.scaleForPixelHeight (faceId, pixelHeight);
    if (scale <= 0.0f)
    {
        return 0;
    }
    int ascentUnits = 0;
    int descentUnits = 0;
    cache.fontMetrics (faceId, ascentUnits, descentUnits);
    int ascentPx = roundHalfUpInt (static_cast<float> (ascentUnits) * scale);
    if (ascentPx < 0)
    {
        ascentPx = 0;
    }
    if (ascentPx > pixelHeight)
    {
        ascentPx = pixelHeight;
    }
    return ascentPx;
}

int descentPxForFont (const Font& font, int pixelHeight) noexcept
{
    return pixelHeight - ascentPxForFont (font, pixelHeight);
}
}

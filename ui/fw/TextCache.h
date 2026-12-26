// Story 45 (Epic 3 P3): font faces and the 8-bit glyph coverage cache built on
// the vendored stb_truetype (D45-b). UI thread only; no locking.
#pragma once

#include "base/String.h"

#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <tuple>
#include <vector>

namespace gc
{
namespace detail
{
// Decodes the UTF-8 bytes of a String to codepoints; malformed bytes become U+FFFD.
inline std::vector<char32_t> decodeUtf8Codepoints (const String& text)
{
    std::vector<char32_t> out;
    const std::string& bytes = text.stdString();
    std::size_t i = 0;
    while (i < bytes.size())
    {
        const auto b0 = static_cast<unsigned char> (bytes[i]);
        char32_t cp = 0xFFFD;
        std::size_t extra = 0;
        if (b0 < 0x80u)
        {
            cp = b0;
        }
        else if ((b0 & 0xE0u) == 0xC0u)
        {
            cp = b0 & 0x1Fu;
            extra = 1;
        }
        else if ((b0 & 0xF0u) == 0xE0u)
        {
            cp = b0 & 0x0Fu;
            extra = 2;
        }
        else if ((b0 & 0xF8u) == 0xF0u)
        {
            cp = b0 & 0x07u;
            extra = 3;
        }

        if (extra > 0)
        {
            bool ok = i + extra < bytes.size();
            for (std::size_t j = 1; ok && j <= extra; ++j)
            {
                const auto bx = static_cast<unsigned char> (bytes[i + j]);
                if ((bx & 0xC0u) != 0x80u)
                {
                    ok = false;
                }
                else
                {
                    cp = (cp << 6) | (bx & 0x3Fu);
                }
            }
            if (ok)
            {
                i += extra + 1;
                out.push_back (cp);
                continue;
            }
            cp = 0xFFFD;
        }
        out.push_back (cp);
        ++i;
    }
    return out;
}
} // namespace detail

class TextCache
{
public:
    struct Glyph
    {
        int width = 0;
        int height = 0;
        int xoff = 0;
        int yoff = 0;
        int advance = 0;
        std::vector<std::uint8_t> coverage; // row-major width * height, 8-bit
    };

    static TextCache& instance() noexcept;

    TextCache();
    ~TextCache();
    TextCache (const TextCache&) = delete;
    TextCache& operator= (const TextCache&) = delete;

    bool addFace (int faceId, const std::uint8_t* data, std::size_t size, int collectionIndex);
    bool faceReady (int faceId) const noexcept;
    void removeAllFaces() noexcept;

    // stb_truetype scales and metrics. Zero / empty when the face is not ready.
    float scaleForPixelHeight (int faceId, int pixelHeight) const noexcept;
    void fontMetrics (int faceId, int& ascent, int& descent) const noexcept;
    float advance (int faceId, float scale, char32_t codepoint) const noexcept;
    float kern (int faceId, float scale, char32_t first, char32_t second) const noexcept;

    // Rasterises on a miss; the returned reference stays valid until clearGlyphs/removeAllFaces.
    const Glyph& glyph (int faceId, int pixelHeight, char32_t codepoint);
    const Glyph& emptyGlyph() const noexcept { return blank; }

    float measure (int faceId, int pixelHeight, const String& text) const noexcept;

    std::size_t glyphCount() const noexcept { return glyphs.size(); }
    void clearGlyphs() noexcept { glyphs.clear(); }

private:
    struct Face;
    struct GlyphKey
    {
        int faceId = 0;
        int pixelHeight = 0;
        char32_t codepoint = 0;

        bool operator< (const GlyphKey& other) const noexcept
        {
            return std::tie (faceId, pixelHeight, codepoint)
                 < std::tie (other.faceId, other.pixelHeight, other.codepoint);
        }
    };

    std::map<int, std::unique_ptr<Face>> faces;
    std::map<GlyphKey, Glyph> glyphs;
    Glyph blank;
};
}

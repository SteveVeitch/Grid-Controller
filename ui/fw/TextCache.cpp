// Story 45 (Epic 3 P3): the only ui/fw translation unit that includes
// stb_truetype.h's declarations. Font bytes come only from the OS through the
// shell loader, never from a user file, so the header's no-bounds-check
// design is acceptable.
#include "ui/fw/TextCache.h"

#include <stb_truetype.h>

#include <algorithm>
#include <cstring>
#include <utility>

namespace gc
{
struct TextCache::Face
{
    std::vector<std::uint8_t> data;
    stbtt_fontinfo info {};
    bool ready = false;
};

TextCache::TextCache() = default;
TextCache::~TextCache() = default;

TextCache& TextCache::instance() noexcept
{
    static TextCache cache;
    return cache;
}

bool TextCache::addFace (int faceId, const std::uint8_t* data, std::size_t size, int collectionIndex)
{
    if (data == nullptr || size == 0)
    {
        return false;
    }

    auto face = std::make_unique<Face>();
    face->data.assign (data, data + size);

    const int offset = stbtt_GetFontOffsetForIndex (face->data.data(), collectionIndex);
    const int usableOffset = offset >= 0 ? offset : 0;
    if (! stbtt_InitFont (&face->info, face->data.data(), usableOffset))
    {
        return false;
    }
    face->ready = true;

    faces[faceId] = std::move (face);
    clearGlyphs();
    return true;
}

bool TextCache::faceReady (int faceId) const noexcept
{
    const auto it = faces.find (faceId);
    return it != faces.end() && it->second != nullptr && it->second->ready;
}

void TextCache::removeAllFaces() noexcept
{
    faces.clear();
    clearGlyphs();
}

float TextCache::scaleForPixelHeight (int faceId, int pixelHeight) const noexcept
{
    const auto it = faces.find (faceId);
    if (it == faces.end() || it->second == nullptr || ! it->second->ready || pixelHeight <= 0)
    {
        return 0.0f;
    }
    return stbtt_ScaleForPixelHeight (&it->second->info, static_cast<float> (pixelHeight));
}

void TextCache::fontMetrics (int faceId, int& ascent, int& descent) const noexcept
{
    ascent = 0;
    descent = 0;
    const auto it = faces.find (faceId);
    if (it == faces.end() || it->second == nullptr || ! it->second->ready)
    {
        return;
    }
    int lineGap = 0;
    stbtt_GetFontVMetrics (&it->second->info, &ascent, &descent, &lineGap);
}

float TextCache::advance (int faceId, float scale, char32_t codepoint) const noexcept
{
    const auto it = faces.find (faceId);
    if (it == faces.end() || it->second == nullptr || ! it->second->ready)
    {
        return 0.0f;
    }
    int adv = 0;
    int leftBearing = 0;
    stbtt_GetCodepointHMetrics (&it->second->info, static_cast<int> (codepoint), &adv, &leftBearing);
    return static_cast<float> (adv) * scale;
}

float TextCache::kern (int faceId, float scale, char32_t first, char32_t second) const noexcept
{
    const auto it = faces.find (faceId);
    if (it == faces.end() || it->second == nullptr || ! it->second->ready)
    {
        return 0.0f;
    }
    return static_cast<float> (stbtt_GetCodepointKernAdvance (&it->second->info,
                                                             static_cast<int> (first),
                                                             static_cast<int> (second)))
         * scale;
}

const TextCache::Glyph& TextCache::glyph (int faceId, int pixelHeight, char32_t codepoint)
{
    GlyphKey key { faceId, pixelHeight, codepoint };
    const auto found = glyphs.find (key);
    if (found != glyphs.end())
    {
        return found->second;
    }

    Glyph result;
    const auto it = faces.find (faceId);
    if (it != faces.end() && it->second != nullptr && it->second->ready && pixelHeight > 0)
    {
        const float scale = stbtt_ScaleForPixelHeight (&it->second->info, static_cast<float> (pixelHeight));
        int gw = 0;
        int gh = 0;
        int gxoff = 0;
        int gyoff = 0;
        unsigned char* bitmap = stbtt_GetCodepointBitmap (&it->second->info, scale, scale,
                                                          static_cast<int> (codepoint),
                                                          &gw, &gh, &gxoff, &gyoff);
        if (bitmap != nullptr)
        {
            result.width = gw;
            result.height = gh;
            result.xoff = gxoff;
            result.yoff = gyoff;
            result.coverage.assign (bitmap, bitmap + static_cast<std::size_t> (gw) * static_cast<std::size_t> (gh));
            stbtt_FreeBitmap (bitmap, nullptr);
        }
    }

    const auto inserted = glyphs.emplace (key, std::move (result));
    return inserted.first->second;
}

float TextCache::measure (int faceId, int pixelHeight, const String& text) const noexcept
{
    const float scale = scaleForPixelHeight (faceId, pixelHeight);
    if (scale <= 0.0f)
    {
        return 0.0f;
    }

    const auto codepoints = detail::decodeUtf8Codepoints (text);
    float width = 0.0f;
    char32_t previous = 0;
    bool havePrevious = false;

    for (const char32_t cp : codepoints)
    {
        if (cp == '\n' || cp == '\r')
        {
            break;
        }
        if (cp == '\t')
        {
            width += advance (faceId, scale, ' ') * 4.0f;
            previous = ' ';
            havePrevious = true;
            continue;
        }
        if (havePrevious)
        {
            width += kern (faceId, scale, previous, cp);
        }
        width += advance (faceId, scale, cp);
        previous = cp;
        havePrevious = true;
    }
    return width;
}
}

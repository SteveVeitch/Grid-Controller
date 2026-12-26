// Story 41 (Epic 3 P1): throwaway software canvas for the host spike card.

#include "ui/fw/SpikeCanvas.h"

#include <stb_truetype.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>
#include <utility>
#include <vector>

namespace gc
{
namespace
{
struct Utf8Step
{
    int codepoint;
    int bytes;
};

Utf8Step decodeUtf8 (const unsigned char* p)
{
    const unsigned char c = p[0];
    if (c < 0x80)
        return { static_cast<int> (c), 1 };

    if ((c & 0xE0) == 0xC0 && (p[1] & 0xC0) == 0x80)
        return { ((c & 0x1F) << 6) | (p[1] & 0x3F), 2 };

    if ((c & 0xF0) == 0xE0 && (p[1] & 0xC0) == 0x80 && (p[2] & 0xC0) == 0x80)
        return { ((c & 0x0F) << 12) | ((p[1] & 0x3F) << 6) | (p[2] & 0x3F), 3 };

    if ((c & 0xF8) == 0xF0 && (p[1] & 0xC0) == 0x80 && (p[2] & 0xC0) == 0x80 && (p[3] & 0xC0) == 0x80)
        return { ((c & 0x07) << 18) | ((p[1] & 0x3F) << 12) | ((p[2] & 0x3F) << 6) | (p[3] & 0x3F), 4 };

    return { static_cast<int> (c), 1 };
}

std::uint32_t blendArgb (std::uint32_t dst, std::uint32_t src, std::uint8_t coverage)
{
    if (coverage == 0)
        return dst;

    const std::uint32_t srcAlpha = (src >> 24) & 0xFFu;
    const std::uint32_t alpha = (srcAlpha * static_cast<std::uint32_t> (coverage)) / 255u;
    if (alpha == 0)
        return dst;

    const std::uint32_t r = (((src >> 16) & 0xFFu) * alpha + ((dst >> 16) & 0xFFu) * (255u - alpha)) / 255u;
    const std::uint32_t g = (((src >> 8) & 0xFFu) * alpha + ((dst >> 8) & 0xFFu) * (255u - alpha)) / 255u;
    const std::uint32_t b = ((src & 0xFFu) * alpha + (dst & 0xFFu) * (255u - alpha)) / 255u;
    const std::uint32_t a = std::max (alpha, (dst >> 24) & 0xFFu);
    return (a << 24) | (r << 16) | (g << 8) | b;
}
} // namespace

struct SpikeCanvas::FontFace
{
    std::vector<std::uint8_t> data;
    stbtt_fontinfo info {};
    bool ready = false;

    struct Key
    {
        int codepoint = 0;
        int pixelHeight = 0;
        bool operator< (const Key& other) const
        {
            if (pixelHeight != other.pixelHeight)
                return pixelHeight < other.pixelHeight;
            return codepoint < other.codepoint;
        }
    };

    struct Glyph
    {
        int width = 0;
        int height = 0;
        int xoff = 0;
        int yoff = 0;
        int advance = 0;
        std::vector<std::uint8_t> bitmap;
    };

    std::map<Key, Glyph> cache;
};

SpikeCanvas::SpikeCanvas() = default;
SpikeCanvas::~SpikeCanvas() = default;

void SpikeCanvas::setTarget (std::uint32_t* newPixels, int physicalWidth, int physicalHeight, float newScale)
{
    pixels = newPixels;
    physW = physicalWidth;
    physH = physicalHeight;
    scale = newScale > 0.01f ? newScale : 1.0f;
    clipStack[0] = { 0, 0, physW, physH };
    clipDepth = 1;
}

void SpikeCanvas::setClipPhysical (int x, int y, int w, int h)
{
    const int x0 = std::max (0, x);
    const int y0 = std::max (0, y);
    const int x1 = std::min (physW, x + w);
    const int y1 = std::min (physH, y + h);
    clipStack[0] = { x0, y0, std::max (0, x1 - x0), std::max (0, y1 - y0) };
    clipDepth = 1;
}

void SpikeCanvas::setClipLogical (float x, float y, float w, float h)
{
    const int nx0 = static_cast<int> (std::floor (static_cast<double> (x) * scale));
    const int ny0 = static_cast<int> (std::floor (static_cast<double> (y) * scale));
    const int nx1 = static_cast<int> (std::ceil (static_cast<double> (x + w) * scale));
    const int ny1 = static_cast<int> (std::ceil (static_cast<double> (y + h) * scale));

    const ClipRect& current = clipStack[clipDepth - 1];
    const int x0 = std::max (current.x, nx0);
    const int y0 = std::max (current.y, ny0);
    const int x1 = std::min (current.x + current.w, nx1);
    const int y1 = std::min (current.y + current.h, ny1);
    clipStack[clipDepth - 1] = { x0, y0, std::max (0, x1 - x0), std::max (0, y1 - y0) };
}

void SpikeCanvas::pushClip()
{
    if (clipDepth < static_cast<int> (clipStack.size()))
    {
        clipStack[clipDepth] = clipStack[clipDepth - 1];
        ++clipDepth;
    }
}

void SpikeCanvas::popClip()
{
    if (clipDepth > 1)
        --clipDepth;
}

SpikeCanvas::ScopedClip::ScopedClip (SpikeCanvas& canvasIn, float x, float y, float w, float h)
    : canvas (canvasIn)
{
    canvas.pushClip();
    canvas.setClipLogical (x, y, w, h);
}

SpikeCanvas::ScopedClip::~ScopedClip()
{
    canvas.popClip();
}

bool SpikeCanvas::addFont (int faceId, const std::uint8_t* data, std::size_t size, int collectionIndex)
{
    if (faceId < 0 || faceId >= static_cast<int> (fonts.size()) || data == nullptr || size == 0)
        return false;

    auto face = std::make_unique<FontFace>();
    face->data.assign (data, data + size);
    const int offset = stbtt_GetFontOffsetForIndex (face->data.data(), collectionIndex);
    if (offset < 0 || ! stbtt_InitFont (&face->info, face->data.data(), offset))
        return false;

    face->ready = true;
    fonts[static_cast<std::size_t> (faceId)] = std::move (face);
    return true;
}

void SpikeCanvas::blendPixel (int px, int py, std::uint32_t argb, std::uint8_t coverage)
{
    if (pixels == nullptr || px < 0 || py < 0 || px >= physW || py >= physH)
        return;

    const ClipRect& clip = clipStack[clipDepth - 1];
    if (px < clip.x || py < clip.y || px >= clip.x + clip.w || py >= clip.y + clip.h)
        return;

    const std::size_t index = static_cast<std::size_t> (py) * static_cast<std::size_t> (physW)
                            + static_cast<std::size_t> (px);
    pixels[index] = blendArgb (pixels[index], argb, coverage);
}

void SpikeCanvas::fillAll (std::uint32_t argb)
{
    if (pixels == nullptr)
        return;

    const ClipRect clip = clipStack[clipDepth - 1];
    for (int y = clip.y; y < clip.y + clip.h; ++y)
    {
        std::uint32_t* row = pixels + static_cast<std::size_t> (y) * static_cast<std::size_t> (physW);
        for (int x = clip.x; x < clip.x + clip.w; ++x)
            row[x] = argb;
    }
}

void SpikeCanvas::fillRect (float x, float y, float w, float h, std::uint32_t argb)
{
    if (pixels == nullptr || ! (w > 0.0f) || ! (h > 0.0f))
        return;

    const int px0 = static_cast<int> (std::floor (static_cast<double> (x) * scale));
    const int py0 = static_cast<int> (std::floor (static_cast<double> (y) * scale));
    const int px1 = static_cast<int> (std::ceil (static_cast<double> (x + w) * scale));
    const int py1 = static_cast<int> (std::ceil (static_cast<double> (y + h) * scale));

    const ClipRect& clip = clipStack[clipDepth - 1];
    const int x0 = std::max (clip.x, std::max (0, px0));
    const int y0 = std::max (clip.y, std::max (0, py0));
    const int x1 = std::min (clip.x + clip.w, std::min (physW, px1));
    const int y1 = std::min (clip.y + clip.h, std::min (physH, py1));
    if (x1 <= x0 || y1 <= y0)
        return;

    for (int py = y0; py < y1; ++py)
    {
        std::uint32_t* row = pixels + static_cast<std::size_t> (py) * static_cast<std::size_t> (physW);
        for (int px = x0; px < x1; ++px)
            row[px] = argb;
    }
}

void SpikeCanvas::strokeRect (float x, float y, float w, float h, float thickness, std::uint32_t argb)
{
    const float t = std::max (1.0f, thickness);
    fillRect (x, y, w, t, argb);
    fillRect (x, y + h - t, w, t, argb);
    fillRect (x, y, t, h, argb);
    fillRect (x + w - t, y, t, h, argb);
}

void SpikeCanvas::drawText (int faceId, const char* utf8, float x, float top, float pixelSize, std::uint32_t argb)
{
    if (pixels == nullptr || utf8 == nullptr || faceId < 0 || faceId >= static_cast<int> (fonts.size()))
        return;

    FontFace* face = fonts[static_cast<std::size_t> (faceId)].get();
    if (face == nullptr || ! face->ready)
        return;

    const int pixelHeight = std::max (1, static_cast<int> (std::lround (static_cast<double> (pixelSize) * scale)));
    const float fscale = stbtt_ScaleForPixelHeight (&face->info, static_cast<float> (pixelHeight));

    int ascent = 0;
    int descent = 0;
    int lineGap = 0;
    stbtt_GetFontVMetrics (&face->info, &ascent, &descent, &lineGap);
    const int baselineY = static_cast<int> (std::lround (static_cast<double> (top) * scale))
                        + static_cast<int> (std::lround (static_cast<double> (ascent) * fscale));

    int penX = static_cast<int> (std::lround (static_cast<double> (x) * scale));
    int previous = 0;

    const auto* p = reinterpret_cast<const unsigned char*> (utf8);
    while (*p != 0)
    {
        const Utf8Step step = decodeUtf8 (p);
        const int codepoint = step.codepoint;

        FontFace::Key key;
        key.codepoint = codepoint;
        key.pixelHeight = pixelHeight;
        auto it = face->cache.find (key);
        if (it == face->cache.end())
        {
            FontFace::Glyph glyph;
            int advance = 0;
            int leftBearing = 0;
            stbtt_GetCodepointHMetrics (&face->info, codepoint, &advance, &leftBearing);
            glyph.advance = static_cast<int> (std::lround (static_cast<double> (advance) * fscale));

            int gw = 0;
            int gh = 0;
            int xoff = 0;
            int yoff = 0;
            unsigned char* bitmap = stbtt_GetCodepointBitmap (&face->info, fscale, fscale, codepoint,
                                                              &gw, &gh, &xoff, &yoff);
            if (bitmap != nullptr && gw > 0 && gh > 0)
            {
                glyph.width = gw;
                glyph.height = gh;
                glyph.xoff = xoff;
                glyph.yoff = yoff;
                glyph.bitmap.assign (bitmap, bitmap + static_cast<std::size_t> (gw) * static_cast<std::size_t> (gh));
            }
            if (bitmap != nullptr)
                stbtt_FreeBitmap (bitmap, nullptr);

            it = face->cache.emplace (key, std::move (glyph)).first;
        }

        if (previous != 0)
        {
            const int kern = stbtt_GetCodepointKernAdvance (&face->info, previous, codepoint);
            penX += static_cast<int> (std::lround (static_cast<double> (kern) * fscale));
        }

        const FontFace::Glyph& glyph = it->second;
        if (glyph.width > 0 && glyph.height > 0)
        {
            const int originX = penX + glyph.xoff;
            const int originY = baselineY + glyph.yoff;
            for (int row = 0; row < glyph.height; ++row)
            {
                const std::uint8_t* source = glyph.bitmap.data() + static_cast<std::size_t> (row) * static_cast<std::size_t> (glyph.width);
                for (int col = 0; col < glyph.width; ++col)
                {
                    const std::uint8_t coverage = source[col];
                    if (coverage != 0)
                        blendPixel (originX + col, originY + row, argb, coverage);
                }
            }
        }

        penX += glyph.advance;
        previous = codepoint;
        p += step.bytes;
    }
}

float SpikeCanvas::textWidth (int faceId, const char* utf8, float pixelSize) const
{
    if (utf8 == nullptr || faceId < 0 || faceId >= static_cast<int> (fonts.size()))
        return 0.0f;

    const FontFace* face = fonts[static_cast<std::size_t> (faceId)].get();
    if (face == nullptr || ! face->ready)
        return 0.0f;

    const float pixelHeight = std::max (1.0f, pixelSize * scale);
    const float fscale = stbtt_ScaleForPixelHeight (&face->info, pixelHeight);
    float width = 0.0f;
    int previous = 0;
    const auto* p = reinterpret_cast<const unsigned char*> (utf8);
    while (*p != 0)
    {
        const Utf8Step step = decodeUtf8 (p);
        const int codepoint = step.codepoint;
        if (previous != 0)
            width += static_cast<float> (stbtt_GetCodepointKernAdvance (&face->info, previous, codepoint)) * fscale;
        int advance = 0;
        int leftBearing = 0;
        stbtt_GetCodepointHMetrics (&face->info, codepoint, &advance, &leftBearing);
        width += static_cast<float> (advance) * fscale;
        previous = codepoint;
        p += step.bytes;
    }
    return width / scale;
}
}

// Story 45 (Epic 3 P3): Graphics implementation - the pinned rendering
// semantics recorded in the story file (blend formula, rounding, clip, AA
// lines, text box layout, ellipsis and squeeze).
#include "ui/fw/Graphics.h"

#include "ui/fw/TextCache.h"

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

namespace gc
{
namespace
{
inline int roundHalfUpInt (float value) noexcept
{
    return static_cast<int> (std::floor (value + 0.5f));
}

std::string encodeUtf8 (const std::vector<char32_t>& codepoints, std::size_t count)
{
    std::string out;
    for (std::size_t i = 0; i < count && i < codepoints.size(); ++i)
    {
        const char32_t cp = codepoints[i];
        if (cp < 0x80u)
        {
            out += static_cast<char> (cp);
        }
        else if (cp < 0x800u)
        {
            out += static_cast<char> (0xC0u | (cp >> 6));
            out += static_cast<char> (0x80u | (cp & 0x3Fu));
        }
        else if (cp < 0x10000u)
        {
            out += static_cast<char> (0xE0u | (cp >> 12));
            out += static_cast<char> (0x80u | ((cp >> 6) & 0x3Fu));
            out += static_cast<char> (0x80u | (cp & 0x3Fu));
        }
        else
        {
            out += static_cast<char> (0xF0u | (cp >> 18));
            out += static_cast<char> (0x80u | ((cp >> 12) & 0x3Fu));
            out += static_cast<char> (0x80u | ((cp >> 6) & 0x3Fu));
            out += static_cast<char> (0x80u | (cp & 0x3Fu));
        }
    }
    return out;
}
} // namespace

Graphics::Graphics (Canvas& targetCanvas) : canvas (&targetCanvas) {}

Graphics::Graphics (Image& targetImage) : canvas (&targetImage.canvas()) {}

void Graphics::setScaleFactor (float newScale) noexcept
{
    if (newScale > 0.01f)
    {
        scale = newScale;
    }
}

void Graphics::setOrigin (int deviceX, int deviceY) noexcept
{
    originX = deviceX;
    originY = deviceY;
}

Rect<int> Graphics::toDevice (Rect<int> rect) const noexcept
{
    const int x0 = roundHalfUpInt (static_cast<float> (rect.x) * scale + static_cast<float> (originX));
    const int y0 = roundHalfUpInt (static_cast<float> (rect.y) * scale + static_cast<float> (originY));
    const int x1 = roundHalfUpInt (static_cast<float> (rect.x + rect.w) * scale + static_cast<float> (originX));
    const int y1 = roundHalfUpInt (static_cast<float> (rect.y + rect.h) * scale + static_cast<float> (originY));
    return Rect<int> (x0, y0, x1 - x0, y1 - y0);
}

Rect<int> Graphics::toDevice (Rect<float> rect) const noexcept
{
    const int x0 = roundHalfUpInt (rect.x * scale + static_cast<float> (originX));
    const int y0 = roundHalfUpInt (rect.y * scale + static_cast<float> (originY));
    const int x1 = roundHalfUpInt ((rect.x + rect.w) * scale + static_cast<float> (originX));
    const int y1 = roundHalfUpInt ((rect.y + rect.h) * scale + static_cast<float> (originY));
    return Rect<int> (x0, y0, x1 - x0, y1 - y0);
}

void Graphics::fillAll (Colour fillColour) noexcept
{
    if (canvas != nullptr)
    {
        canvas->fillRect (0, 0, canvas->width(), canvas->height(), fillColour);
    }
}

void Graphics::fillAll() noexcept
{
    fillRect (getClipBounds());
}

void Graphics::fillRect (int x, int y, int width, int height) noexcept
{
    if (width <= 0 || height <= 0)
    {
        return;
    }
    fillRect (Rect<int> (x, y, width, height));
}

void Graphics::fillRect (Rect<int> rect) noexcept
{
    if (canvas == nullptr || rect.w <= 0 || rect.h <= 0)
    {
        return;
    }
    const Rect<int> dev = toDevice (rect);
    canvas->fillRect (dev.x, dev.y, dev.w, dev.h, colour);
}

void Graphics::fillRect (Rect<float> rect) noexcept
{
    if (canvas == nullptr || rect.w <= 0.0f || rect.h <= 0.0f)
    {
        return;
    }
    const Rect<int> dev = toDevice (rect);
    canvas->fillRect (dev.x, dev.y, dev.w, dev.h, colour);
}

void Graphics::drawRect (Rect<int> rect, int lineThickness) noexcept
{
    const int t = lineThickness < 1 ? 1 : lineThickness;
    if (rect.w < 2 * t || rect.h < 2 * t)
    {
        fillRect (rect);
        return;
    }
    fillRect (Rect<int> (rect.x, rect.y, t, rect.h));
    fillRect (Rect<int> (rect.x + rect.w - t, rect.y, t, rect.h));
    fillRect (Rect<int> (rect.x + t, rect.y, rect.w - 2 * t, t));
    fillRect (Rect<int> (rect.x + t, rect.y + rect.h - t, rect.w - 2 * t, t));
}

void Graphics::drawRect (Rect<float> rect, float lineThickness) noexcept
{
    const float t = lineThickness < 1.0f ? 1.0f : lineThickness;
    if (rect.w < 2.0f * t || rect.h < 2.0f * t)
    {
        fillRect (rect);
        return;
    }
    fillRect (Rect<float> (rect.x, rect.y, t, rect.h));
    fillRect (Rect<float> (rect.x + rect.w - t, rect.y, t, rect.h));
    fillRect (Rect<float> (rect.x + t, rect.y, rect.w - 2.0f * t, t));
    fillRect (Rect<float> (rect.x + t, rect.y + rect.h - t, rect.w - 2.0f * t, t));
}

void Graphics::drawText (const String& text, Rect<int> area, Justification justification,
                         bool useEllipses) noexcept
{
    if (canvas == nullptr)
    {
        return;
    }
    drawTextImpl (text, toDevice (area), justification, useEllipses, 1.0f);
}

void Graphics::drawText (const String& text, int x, int y, int width, int height,
                         Justification justification, bool useEllipses) noexcept
{
    drawText (text, Rect<int> (x, y, width, height), justification, useEllipses);
}

void Graphics::drawFittedText (const String& text, Rect<int> area, Justification justification,
                               int maximumNumberOfLines,
                               float minimumHorizontalScale) noexcept
{
    if (canvas == nullptr)
    {
        return;
    }

    // All pane call sites pass one line; multi-line wrapping is not implemented.
    (void) maximumNumberOfLines;

    const String trimmed = text.trim();
    if (trimmed.isEmpty())
    {
        return;
    }

    const int faceId = faceIdForFont (font);
    if (faceId < 0)
    {
        return;
    }

    const int pixelHeight = pixelHeightForFont (font, scale);
    const Rect<int> box = toDevice (area);
    if (box.w <= 0 || box.h <= 0)
    {
        return;
    }

    TextCache& cache = TextCache::instance();
    const float minScale = minimumHorizontalScale <= 0.0f ? 0.0f : minimumHorizontalScale;
    const float naturalWidth = cache.measure (faceId, pixelHeight, trimmed);

    if (naturalWidth <= static_cast<float> (box.w))
    {
        drawTextImpl (trimmed, box, justification, false, 1.0f);
        return;
    }

    if (naturalWidth * minScale < static_cast<float> (box.w))
    {
        const float compress = static_cast<float> (box.w) / (naturalWidth + 0.01f);
        drawTextImpl (trimmed, box, justification, false, compress);
        return;
    }

    // Minimum scale plus an ellipsis cut at the last whole-character boundary.
    const String dots ("...");
    if (cache.measure (faceId, pixelHeight, dots) * minScale > static_cast<float> (box.w))
    {
        return;
    }

    const auto codepoints = detail::decodeUtf8Codepoints (trimmed);
    std::size_t count = 0;
    while (count < codepoints.size() && codepoints[count] != '\n' && codepoints[count] != '\r')
    {
        ++count;
    }

    std::size_t best = 0;
    for (std::size_t n = 0; n <= count; ++n)
    {
        const String candidate = String (encodeUtf8 (codepoints, n)) + dots;
        if (cache.measure (faceId, pixelHeight, candidate) * minScale <= static_cast<float> (box.w))
        {
            best = n;
        }
        else
        {
            break;
        }
    }

    const String shown = String (encodeUtf8 (codepoints, best)) + dots;
    drawTextImpl (shown, box, justification, false, minScale);
}

void Graphics::drawTextImpl (const String& text, Rect<int> deviceBox, Justification justification,
                             bool useEllipses, float xCompress) noexcept
{
    const int faceId = faceIdForFont (font);
    if (faceId < 0 || canvas == nullptr || deviceBox.w <= 0 || deviceBox.h <= 0 || xCompress <= 0.0f)
    {
        return;
    }

    TextCache& cache = TextCache::instance();
    const int pixelHeight = pixelHeightForFont (font, scale);
    const int ascentPx = ascentPxForFont (font, pixelHeight);
    const int descentPx = pixelHeight - ascentPx;

    const auto codepoints = detail::decodeUtf8Codepoints (text);
    std::size_t count = 0;
    while (count < codepoints.size() && codepoints[count] != '\n' && codepoints[count] != '\r')
    {
        ++count;
    }
    if (count == 0)
    {
        return;
    }

    String shown = String (encodeUtf8 (codepoints, count));
    float measureWidth = cache.measure (faceId, pixelHeight, shown);

    if (useEllipses && measureWidth > static_cast<float> (deviceBox.w))
    {
        const String dots ("...");
        if (cache.measure (faceId, pixelHeight, dots) > static_cast<float> (deviceBox.w))
        {
            return;
        }
        std::size_t best = 0;
        for (std::size_t n = 0; n <= count; ++n)
        {
            const String candidate = String (encodeUtf8 (codepoints, n)) + dots;
            if (cache.measure (faceId, pixelHeight, candidate) <= static_cast<float> (deviceBox.w))
            {
                best = n;
            }
            else
            {
                break;
            }
        }
        shown = String (encodeUtf8 (codepoints, best)) + dots;
        measureWidth = cache.measure (faceId, pixelHeight, shown);
    }

    const float totalWidth = measureWidth * xCompress;

    float startX = 0.0f;
    if (justification.testFlags (Justification::left))
    {
        startX = static_cast<float> (deviceBox.x);
    }
    else if (justification.testFlags (Justification::right))
    {
        startX = static_cast<float> (deviceBox.x + deviceBox.w) - totalWidth;
    }
    else
    {
        startX = static_cast<float> (deviceBox.x) + (static_cast<float> (deviceBox.w) - totalWidth) * 0.5f;
    }

    int baseline = 0;
    if (justification.testFlags (Justification::top))
    {
        baseline = roundHalfUpInt (static_cast<float> (deviceBox.y + ascentPx));
    }
    else if (justification.testFlags (Justification::bottom))
    {
        baseline = roundHalfUpInt (static_cast<float> (deviceBox.y + deviceBox.h - descentPx));
    }
    else
    {
        baseline = deviceBox.y + (deviceBox.h - pixelHeight) / 2 + ascentPx;
    }

    // Curtail horizontally to the layout box; vertical clipping is the clip region's job.
    // (reduceClip pushes one layer; the restoreClip below pops it - no saveClip,
    // which would push a second layer and leak a clip level per drawText.)
    canvas->reduceClip (Rect<int> (deviceBox.x, 0, deviceBox.w, canvas->height()));

    const float positionScale = cache.scaleForPixelHeight (faceId, pixelHeight);
    const auto shownCodepoints = detail::decodeUtf8Codepoints (shown);

    float pen = 0.0f;
    char32_t previous = 0;
    bool havePrevious = false;

    for (const char32_t cp : shownCodepoints)
    {
        if (cp == '\n' || cp == '\r')
        {
            break;
        }
        if (cp == '\t')
        {
            pen += cache.advance (faceId, positionScale, ' ') * 4.0f * xCompress;
            previous = ' ';
            havePrevious = true;
            continue;
        }

        if (havePrevious)
        {
            pen += cache.kern (faceId, positionScale, previous, cp) * xCompress;
        }

        const TextCache::Glyph& glyph = cache.glyph (faceId, pixelHeight, cp);
        if (glyph.width > 0 && glyph.height > 0)
        {
            if (xCompress == 1.0f)
            {
                const int gx = roundHalfUpInt (startX + pen + static_cast<float> (glyph.xoff));
                const int gy = baseline + glyph.yoff;
                for (int row = 0; row < glyph.height; ++row)
                {
                    const std::uint8_t* src = glyph.coverage.data() + static_cast<std::size_t> (row) * static_cast<std::size_t> (glyph.width);
                    for (int col = 0; col < glyph.width; ++col)
                    {
                        if (src[col] != 0)
                        {
                            canvas->blendCoverage (gx + col, gy + row, colour, src[col]);
                        }
                    }
                }
            }
            else
            {
                const int outW = std::max (1, roundHalfUpInt (static_cast<float> (glyph.width) * xCompress));
                const int gx = roundHalfUpInt (startX + pen + static_cast<float> (glyph.xoff) * xCompress);
                const int gy = baseline + glyph.yoff;
                const float inverse = 1.0f / xCompress;
                for (int row = 0; row < glyph.height; ++row)
                {
                    const std::uint8_t* src = glyph.coverage.data() + static_cast<std::size_t> (row) * static_cast<std::size_t> (glyph.width);
                    for (int j = 0; j < outW; ++j)
                    {
                        const float srcStart = static_cast<float> (j) * inverse;
                        const float srcEnd = static_cast<float> (j + 1) * inverse;
                        const int cStart = static_cast<int> (std::floor (srcStart));
                        const int cEnd = static_cast<int> (std::ceil (srcEnd));
                        float weighted = 0.0f;
                        for (int c = cStart; c < cEnd; ++c)
                        {
                            if (c < 0 || c >= glyph.width)
                            {
                                continue;
                            }
                            const float overlap = std::min (srcEnd, static_cast<float> (c + 1))
                                                - std::max (srcStart, static_cast<float> (c));
                            if (overlap > 0.0f)
                            {
                                weighted += static_cast<float> (src[c]) * overlap;
                            }
                        }
                        const float span = srcEnd - srcStart;
                        int cov = span > 0.0f ? roundHalfUpInt (weighted / span) : 0;
                        cov = std::clamp (cov, 0, 255);
                        if (cov > 0)
                        {
                            canvas->blendCoverage (gx + j, gy + row, colour, static_cast<std::uint8_t> (cov));
                        }
                    }
                }
            }
        }

        pen += cache.advance (faceId, positionScale, cp) * xCompress;
        previous = cp;
        havePrevious = true;
    }

    canvas->restoreClip();
}

void Graphics::drawLineDevice (float x1, float y1, float x2, float y2, float thickness) noexcept
{
    if (canvas == nullptr)
    {
        return;
    }

    const float dx = x2 - x1;
    const float dy = y2 - y1;
    const float length = std::sqrt (dx * dx + dy * dy);
    if (length < 1e-4f)
    {
        return;
    }

    const bool horizontalMajor = std::fabs (dx) >= std::fabs (dy);
    const float majorDelta = horizontalMajor ? dx : dy;
    const float minorDelta = horizontalMajor ? dy : dx;
    const float m0 = horizontalMajor ? x1 : y1;
    const float m1 = horizontalMajor ? x2 : y2;
    const float n0 = horizontalMajor ? y1 : x1;
    const float majorLen = std::fabs (majorDelta);
    const float span = std::max (1.0f, thickness) * length / majorLen;
    const float slope = minorDelta / majorDelta;

    const float loM = std::min (m0, m1);
    const float hiM = std::max (m0, m1);
    const int pStart = static_cast<int> (std::floor (loM));
    const int pEnd = static_cast<int> (std::ceil (hiM)) - 1;

    for (int p = pStart; p <= pEnd; ++p)
    {
        const float majorOverlap = std::min (static_cast<float> (p + 1), hiM)
                                 - std::max (static_cast<float> (p), loM);
        if (majorOverlap <= 0.0f)
        {
            continue;
        }

        const float minorCentre = n0 + (static_cast<float> (p) + 0.5f - m0) * slope;
        const float lo = minorCentre - span * 0.5f;
        const float hi = minorCentre + span * 0.5f;
        const int qStart = static_cast<int> (std::floor (lo));
        const int qEnd = static_cast<int> (std::ceil (hi)) - 1;

        for (int q = qStart; q <= qEnd; ++q)
        {
            const float minorOverlap = std::min (static_cast<float> (q + 1), hi)
                                     - std::max (static_cast<float> (q), lo);
            if (minorOverlap <= 0.0f)
            {
                continue;
            }
            const float coverage = std::min (1.0f, majorOverlap) * std::min (1.0f, minorOverlap);
            const int cov = std::clamp (roundHalfUpInt (255.0f * coverage), 0, 255);
            if (cov <= 0)
            {
                continue;
            }
            if (horizontalMajor)
            {
                canvas->blendCoverage (p, q, colour, static_cast<std::uint8_t> (cov));
            }
            else
            {
                canvas->blendCoverage (q, p, colour, static_cast<std::uint8_t> (cov));
            }
        }
    }
}

void Graphics::drawLine (LineSeg<float> line, float lineThickness) noexcept
{
    drawLine (line.start.x, line.start.y, line.end.x, line.end.y, lineThickness);
}

void Graphics::drawLine (float x1, float y1, float x2, float y2, float lineThickness) noexcept
{
    const float dx1 = x1 * scale + static_cast<float> (originX);
    const float dy1 = y1 * scale + static_cast<float> (originY);
    const float dx2 = x2 * scale + static_cast<float> (originX);
    const float dy2 = y2 * scale + static_cast<float> (originY);
    drawLineDevice (dx1, dy1, dx2, dy2, std::max (1.0f, lineThickness * scale));
}

void Graphics::drawDashedLine (LineSeg<float> line, const float* dashLengths, int numDashLengths,
                               float lineThickness, int startDashIndex) noexcept
{
    if (canvas == nullptr || dashLengths == nullptr || numDashLengths <= 0)
    {
        return;
    }

    const float x1 = line.start.x * scale + static_cast<float> (originX);
    const float y1 = line.start.y * scale + static_cast<float> (originY);
    const float x2 = line.end.x * scale + static_cast<float> (originX);
    const float y2 = line.end.y * scale + static_cast<float> (originY);
    const float dx = x2 - x1;
    const float dy = y2 - y1;
    const float total = std::sqrt (dx * dx + dy * dy);
    if (total < 1e-4f)
    {
        return;
    }

    const float ux = dx / total;
    const float uy = dy / total;
    const float thickness = std::max (1.0f, lineThickness * scale);

    float pos = 0.0f;
    int k = startDashIndex;
    int guard = 0;
    while (pos < total && guard < 1000000)
    {
        const int idx = ((k % numDashLengths) + numDashLengths) % numDashLengths;
        const float dash = std::max (0.01f, dashLengths[idx] * scale);
        const float end = std::min (pos + dash, total);
        if (k % 2 == 0)
        {
            drawLineDevice (x1 + ux * pos, y1 + uy * pos, x1 + ux * end, y1 + uy * end, thickness);
        }
        pos += dash;
        ++k;
        ++guard;
    }
}

void Graphics::drawDashedLine (LineSeg<float> line, float lineThickness,
                               float dashLength, float gapLength) noexcept
{
    const float pattern[2] = { dashLength, gapLength };
    drawDashedLine (line, pattern, 2, lineThickness, 0);
}

void Graphics::drawVerticalLine (int x, float top, float bottom) noexcept
{
    fillRect (Rect<float> (static_cast<float> (x), top, 1.0f, bottom - top));
}

bool Graphics::reduceClipRegion (Rect<int> rect) noexcept
{
    if (canvas == nullptr)
    {
        return false;
    }
    return canvas->reduceClip (toDevice (rect));
}

Rect<int> Graphics::getClipBounds() const noexcept
{
    if (canvas == nullptr)
    {
        return Rect<int>();
    }
    const Rect<int> clip = canvas->currentClip();
    if (clip.isEmpty())
    {
        return Rect<int>();
    }
    const int x0 = static_cast<int> (std::floor ((static_cast<float> (clip.x - originX)) / scale + 0.5f));
    const int y0 = static_cast<int> (std::floor ((static_cast<float> (clip.y - originY)) / scale + 0.5f));
    const int x1 = static_cast<int> (std::floor ((static_cast<float> (clip.getRight() - originX)) / scale + 0.5f));
    const int y1 = static_cast<int> (std::floor ((static_cast<float> (clip.getBottom() - originY)) / scale + 0.5f));
    return Rect<int> (x0, y0, x1 - x0, y1 - y0);
}

void Graphics::saveState() noexcept
{
    states.push_back ({ colour, font, canvas != nullptr ? canvas->clipDepth() : 0 });
}

void Graphics::restoreState() noexcept
{
    if (states.empty())
    {
        return;
    }
    colour = states.back().colour;
    font = states.back().font;
    const std::size_t depth = states.back().clipDepth;
    states.pop_back();
    if (canvas != nullptr)
    {
        // reduceClipRegion pushes one clip layer per call; restore the depth
        // the state was saved at, however many reductions happened inside it.
        while (canvas->clipDepth() > depth)
        {
            canvas->restoreClip();
        }
    }
}
}

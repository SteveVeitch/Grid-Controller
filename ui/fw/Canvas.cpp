// Story 45 (Epic 3 P3): software canvas implementation.
#include "ui/fw/Canvas.h"

#include <algorithm>

namespace gc
{
namespace
{
inline std::uint8_t channel (std::uint32_t argb, int shift)
{
    return static_cast<std::uint8_t> ((argb >> shift) & 0xFFu);
}

// The pinned floor-division blend formula used by every drawing op.
inline std::uint32_t blendArgb (std::uint32_t dst, std::uint32_t src, int coverage)
{
    const int a = (static_cast<int> (channel (src, 24)) * coverage) / 255;
    if (a <= 0)
    {
        return dst;
    }

    const int inv = 255 - a;
    const int r = (channel (src, 16) * a + channel (dst, 16) * inv) / 255;
    const int g = (channel (src, 8) * a + channel (dst, 8) * inv) / 255;
    const int b = (channel (src, 0) * a + channel (dst, 0) * inv) / 255;
    const int outA = a + (static_cast<int> (channel (dst, 24)) * inv) / 255;
    return (static_cast<std::uint32_t> (outA) << 24)
         | (static_cast<std::uint32_t> (r) << 16)
         | (static_cast<std::uint32_t> (g) << 8)
         | static_cast<std::uint32_t> (b);
}
} // namespace

Canvas::Canvas (int width, int height)
{
    resize (width, height);
}

bool Canvas::resize (int newW, int newH)
{
    if (newW < 0 || newH < 0)
    {
        return false;
    }
    owned.assign (static_cast<std::size_t> (newW) * static_cast<std::size_t> (newH), 0u);
    target = owned.empty() ? nullptr : owned.data();
    w = newW;
    h = newH;
    setBaseClip ({ 0, 0, w, h });
    resetDirty();
    return true;
}

void Canvas::setTarget (std::uint32_t* pixels, int newW, int newH)
{
    owned.clear();
    target = pixels;
    w = pixels != nullptr ? newW : 0;
    h = pixels != nullptr ? newH : 0;
    setBaseClip ({ 0, 0, w, h });
    resetDirty();
}

PixelBuffer Canvas::view() const noexcept
{
    PixelBuffer buffer;
    buffer.pixels = target;
    buffer.width = w;
    buffer.height = h;
    buffer.dirtyX = dirtyX;
    buffer.dirtyY = dirtyY;
    buffer.dirtyW = dirtyW;
    buffer.dirtyH = dirtyH;
    return buffer;
}

void Canvas::resetDirty() noexcept
{
    dirtyX = 0;
    dirtyY = 0;
    dirtyW = 0;
    dirtyH = 0;
}

void Canvas::markDirty (int x, int y, int dw, int dh) noexcept
{
    if (dw <= 0 || dh <= 0)
    {
        return;
    }
    if (dirtyW <= 0 || dirtyH <= 0)
    {
        dirtyX = x;
        dirtyY = y;
        dirtyW = dw;
        dirtyH = dh;
        return;
    }
    const int left = std::min (dirtyX, x);
    const int top = std::min (dirtyY, y);
    const int right = std::max (dirtyX + dirtyW, x + dw);
    const int bottom = std::max (dirtyY + dirtyH, y + dh);
    dirtyX = left;
    dirtyY = top;
    dirtyW = right - left;
    dirtyH = bottom - top;
}

void Canvas::setBaseClip (Rect<int> clip) noexcept
{
    baseClip = clip;
    clipStack.clear();
}

Rect<int> Canvas::currentClip() const noexcept
{
    return clipStack.empty() ? baseClip : clipStack.back();
}

bool Canvas::reduceClip (Rect<int> clip) noexcept
{
    const Rect<int> result = currentClip().getIntersection (clip);
    clipStack.push_back (result);
    return ! result.isEmpty();
}

void Canvas::saveClip() noexcept
{
    clipStack.push_back (currentClip());
}

void Canvas::restoreClip() noexcept
{
    if (! clipStack.empty())
    {
        clipStack.pop_back();
    }
}

void Canvas::clear (std::uint32_t argb) noexcept
{
    if (target == nullptr || w <= 0 || h <= 0)
    {
        return;
    }
    std::fill (target, target + static_cast<std::size_t> (w) * static_cast<std::size_t> (h), argb);
    markDirty (0, 0, w, h);
}

void Canvas::fillRect (int x, int y, int fillW, int fillH, Colour colour) noexcept
{
    if (target == nullptr || fillW <= 0 || fillH <= 0)
    {
        return;
    }

    const Rect<int> clipped = Rect<int> (x, y, fillW, fillH).getIntersection (currentClip());
    if (clipped.isEmpty())
    {
        return;
    }

    const std::uint32_t src = colour.getARGB();
    for (int py = clipped.y; py < clipped.getBottom(); ++py)
    {
        std::uint32_t* row = target + static_cast<std::size_t> (py) * static_cast<std::size_t> (w);
        for (int px = clipped.x; px < clipped.getRight(); ++px)
        {
            row[px] = blendArgb (row[px], src, 255);
        }
    }
    markDirty (clipped.x, clipped.y, clipped.w, clipped.h);
}

void Canvas::blendCoverage (int x, int y, Colour colour, std::uint8_t coverage) noexcept
{
    if (target == nullptr || coverage == 0)
    {
        return;
    }
    if (x < 0 || y < 0 || x >= w || y >= h)
    {
        return;
    }
    const Rect<int> clip = currentClip();
    if (x < clip.x || y < clip.y || x >= clip.getRight() || y >= clip.getBottom())
    {
        return;
    }

    std::uint32_t& pixel = target[static_cast<std::size_t> (y) * static_cast<std::size_t> (w) + static_cast<std::size_t> (x)];
    pixel = blendArgb (pixel, colour.getARGB(), coverage);
    markDirty (x, y, 1, 1);
}
}

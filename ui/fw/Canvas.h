// Story 45 (Epic 3 P3): the software canvas - an ARGB8888 pixel surface with a
// clip stack and a dirty rectangle (blueprint 1.2). Pixel layout matches
// PixelBuffer: one 0xAARRGGBB word per pixel, row 0 at the top.
#pragma once

#include "ui/fw/Colour.h"
#include "ui/fw/FwMacros.h"
#include "ui/fw/Geometry.h"
#include "ui/fw/PixelBuffer.h"

#include <cstdint>
#include <vector>

namespace gc
{
class Canvas
{
public:
    Canvas() = default;
    Canvas (int width, int height);
    GC_DECLARE_NON_COPYABLE (Canvas)

    // Owning canvases only; clears to transparent black.
    bool resize (int width, int height);

    void setTarget (std::uint32_t* pixels, int width, int height);

    int width() const noexcept { return w; }
    int height() const noexcept { return h; }
    std::uint32_t* pixels() const noexcept { return target; }
    PixelBuffer view() const noexcept;

    // Dirty rectangle in device pixels; every write unions it in.
    void resetDirty() noexcept;
    void markDirty (int x, int y, int dirtyW, int dirtyH) noexcept;
    Rect<int> dirtyRect() const noexcept { return { dirtyX, dirtyY, dirtyW, dirtyH }; }

    // Clip in device pixels. Depth 1 is the base clip; restore at depth 1 is a no-op.
    void setBaseClip (Rect<int> clip) noexcept;
    bool reduceClip (Rect<int> clip) noexcept;
    void saveClip() noexcept;
    void restoreClip() noexcept;
    Rect<int> currentClip() const noexcept;
    std::size_t clipDepth() const noexcept { return clipStack.size(); }

    void clear (std::uint32_t argb) noexcept;
    void fillRect (int x, int y, int fillW, int fillH, Colour colour) noexcept;
    void blendCoverage (int x, int y, Colour colour, std::uint8_t coverage) noexcept;

private:
    std::vector<std::uint32_t> owned;
    std::uint32_t* target = nullptr;
    int w = 0;
    int h = 0;

    Rect<int> baseClip {};
    std::vector<Rect<int>> clipStack;

    int dirtyX = 0;
    int dirtyY = 0;
    int dirtyW = 0;
    int dirtyH = 0;
};
}

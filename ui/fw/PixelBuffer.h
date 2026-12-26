// Story 41 (Epic 3 P1): the pixel buffer a Root::Backend presents.
// Physical pixels, 0xAARRGGBB (memory B,G,R,A on little-endian, matching the
// Win32 top-down DIB and the Android RGBA_8888 surface after an R/B swizzle).
// Story 45's Canvas (ui/fw/Canvas.h) wraps this shape; stories 48 and 49 replace it.

#pragma once

#include <cstdint>

namespace gc
{
struct PixelBuffer
{
    const std::uint32_t* pixels = nullptr;
    int width = 0;
    int height = 0;
    int dirtyX = 0;
    int dirtyY = 0;
    int dirtyW = 0;
    int dirtyH = 0;
};
}

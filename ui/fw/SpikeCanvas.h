// Story 41 (Epic 3 P1): the throwaway test-card canvas.
// Logical coordinates with a physical backing scaled by the display density
// (Android dp) or DPI scale (Windows logical px); text is rasterised through
// the vendored stb_truetype into an 8-bit glyph cache. The real canvas is
// ui/fw/Canvas.h + Font / Graphics / TextCache (story 45); this spike file
// stays with the spike card until stories 48/49.

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>

namespace gc
{
class SpikeCanvas
{
public:
    SpikeCanvas();
    ~SpikeCanvas();

    SpikeCanvas (const SpikeCanvas&) = delete;
    SpikeCanvas& operator= (const SpikeCanvas&) = delete;

    void setTarget (std::uint32_t* pixels, int physicalWidth, int physicalHeight, float scale);
    void setClipPhysical (int x, int y, int w, int h);
    void setClipLogical (float x, float y, float w, float h);

    bool addFont (int faceId, const std::uint8_t* data, std::size_t size, int collectionIndex);

    void fillAll (std::uint32_t argb);
    void fillRect (float x, float y, float w, float h, std::uint32_t argb);
    void strokeRect (float x, float y, float w, float h, float thickness, std::uint32_t argb);

    // Top-left of the line box at (x, top); clipped to the current clip.
    void drawText (int faceId, const char* utf8, float x, float top, float pixelSize, std::uint32_t argb);
    float textWidth (int faceId, const char* utf8, float pixelSize) const;

    struct ScopedClip
    {
        ScopedClip (SpikeCanvas& canvas, float x, float y, float w, float h);
        ~ScopedClip();

        ScopedClip (const ScopedClip&) = delete;
        ScopedClip& operator= (const ScopedClip&) = delete;

    private:
        SpikeCanvas& canvas;
    };

private:
    struct FontFace;

    void pushClip();
    void popClip();
    void blendPixel (int px, int py, std::uint32_t argb, std::uint8_t coverage);

    std::uint32_t* pixels = nullptr;
    int physW = 0;
    int physH = 0;
    float scale = 1.0f;

    struct ClipRect
    {
        int x = 0;
        int y = 0;
        int w = 0;
        int h = 0;
    };

    std::array<ClipRect, 8> clipStack {};
    int clipDepth = 1;

    std::array<std::unique_ptr<FontFace>, 3> fonts;
};
}

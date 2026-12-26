// Story 45 (Epic 3 P3): the drawing context (D45-d, blueprint 1.2 table).
// Logical coordinates are mapped to device pixels by scaleFactor and origin
// (defaults 1.0 and (0, 0); story 46's Root sets them from the component).
#pragma once

#include "base/String.h"
#include "ui/fw/Canvas.h"
#include "ui/fw/Colour.h"
#include "ui/fw/Font.h"
#include "ui/fw/FwMacros.h"
#include "ui/fw/Geometry.h"
#include "ui/fw/Image.h"
#include "ui/fw/Justification.h"

#include <vector>

namespace gc
{
class Graphics
{
public:
    explicit Graphics (Canvas& targetCanvas);
    explicit Graphics (Image& targetImage);
    GC_DECLARE_NON_COPYABLE (Graphics)

    void setScaleFactor (float newScale) noexcept;
    void setOrigin (int deviceX, int deviceY) noexcept;

    void setColour (Colour newColour) noexcept { colour = newColour; }
    Colour getColour() const noexcept { return colour; }
    void setFont (const Font& newFont) noexcept { font = newFont; }
    Font getCurrentFont() const noexcept { return font; }

    void fillAll (Colour fillColour) noexcept;
    void fillAll() noexcept; // current colour over the current clip (story 47)
    void fillRect (int x, int y, int width, int height) noexcept;
    void fillRect (Rect<int> rect) noexcept;
    void fillRect (Rect<float> rect) noexcept;

    void drawRect (Rect<int> rect, int lineThickness = 1) noexcept;
    void drawRect (Rect<float> rect, float lineThickness) noexcept;

    void drawText (const String& text, Rect<int> area, Justification justification,
                   bool useEllipses = false) noexcept;
    void drawText (const String& text, int x, int y, int width, int height,
                   Justification justification, bool useEllipses = false) noexcept;

    void drawFittedText (const String& text, Rect<int> area, Justification justification,
                         int maximumNumberOfLines = 1,
                         float minimumHorizontalScale = 0.7f) noexcept;

    void drawLine (LineSeg<float> line, float lineThickness) noexcept;
    void drawLine (float x1, float y1, float x2, float y2, float lineThickness) noexcept;
    void drawDashedLine (LineSeg<float> line, const float* dashLengths, int numDashLengths,
                         float lineThickness = 1.0f, int startDashIndex = 0) noexcept;
    void drawDashedLine (LineSeg<float> line, float lineThickness = 1.0f,
                         float dashLength = 4.0f, float gapLength = 4.0f) noexcept;
    void drawVerticalLine (int x, float top, float bottom) noexcept;

    bool reduceClipRegion (Rect<int> rect) noexcept;
    Rect<int> getClipBounds() const noexcept;
    void saveState() noexcept;
    void restoreState() noexcept;

private:
    struct SavedState
    {
        Colour colour;
        Font font;
        std::size_t clipDepth = 0;
    };

    Rect<int> toDevice (Rect<int> rect) const noexcept;
    Rect<int> toDevice (Rect<float> rect) const noexcept;
    void drawTextImpl (const String& text, Rect<int> deviceBox, Justification justification,
                       bool useEllipses, float xCompress) noexcept;
    void drawLineDevice (float x1, float y1, float x2, float y2, float thickness) noexcept;

    Canvas* canvas = nullptr;
    float scale = 1.0f;
    int originX = 0;
    int originY = 0;
    Colour colour = Colour (0xFF000000u);
    Font font;
    std::vector<SavedState> states;
};
}

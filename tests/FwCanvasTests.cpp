// Story 45 (Epic 3 P3): pixel-accurate tests for the own ui/fw canvas and text
// stack (Colour, Geometry, Justification, Image, Canvas, Graphics, Font,
// TextCache). The doctest main lives in PadGridTests.cpp; this is a case-only
// TU. All fw types are explicitly qualified with gc:: because the test binary
// also links the old toolkit (which has Colour/Font/Image/Justification).

#include <doctest/doctest.h>

#include "ui/fw/Colour.h"
#include "ui/fw/Geometry.h"
#include "ui/fw/Justification.h"
#include "ui/fw/Image.h"
#include "ui/fw/Graphics.h"
#include "ui/fw/Font.h"
#include "ui/fw/TextCache.h"
#include "ui/fw/Canvas.h"
#include "FwTestFonts.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <string>
#include <vector>

namespace
{
constexpr std::uint32_t kWhite = 0xFFFFFFFFu;
constexpr std::uint32_t kBlack = 0xFF000000u;
constexpr std::uint32_t kRed   = 0xFFFF0000u;
constexpr std::uint32_t kBlue  = 0xFF0000FFu;

int roundHalfUp (float value)
{
    return static_cast<int> (std::floor (value + 0.5f));
}

bool ensureFonts()
{
    const bool ok = gc::Font::systemFontsLoaded() || gc::test::installTestFonts();
    static bool reported = false;
    if (! reported)
    {
        reported = true;
        MESSAGE ("[story 45] test fonts: " << gc::Font::loadReport().stdString());
    }
    return ok;
}

struct InkBounds
{
    int minX = std::numeric_limits<int>::max();
    int minY = std::numeric_limits<int>::max();
    int maxX = -1;
    int maxY = -1;

    bool any() const noexcept { return maxX >= 0; }
    int width() const noexcept { return any() ? maxX - minX + 1 : 0; }
    int height() const noexcept { return any() ? maxY - minY + 1 : 0; }
    float centreX() const noexcept { return any() ? (static_cast<float> (minX) + static_cast<float> (maxX)) * 0.5f : -1.0f; }
    float centreY() const noexcept { return any() ? (static_cast<float> (minY) + static_cast<float> (maxY)) * 0.5f : -1.0f; }
};

InkBounds inkBounds (const gc::Image& image, std::uint32_t background)
{
    InkBounds result;
    for (int y = 0; y < image.getHeight(); ++y)
    {
        for (int x = 0; x < image.getWidth(); ++x)
        {
            if (image.getPixelAt (x, y).getARGB() != background)
            {
                result.minX = std::min (result.minX, x);
                result.minY = std::min (result.minY, y);
                result.maxX = std::max (result.maxX, x);
                result.maxY = std::max (result.maxY, y);
            }
        }
    }
    return result;
}
} // namespace

TEST_SUITE ("story 45 fw canvas")
{
// --- Colour (3) -----------------------------------------------------------

TEST_CASE ("colour: ARGB layout, channel accessors, predicates and equality")
{
    const gc::Colour c (0x11223344u);
    CHECK (c.getARGB() == 0x11223344u);
    CHECK (c.getAlpha() == 0x11u);
    CHECK (c.getRed() == 0x22u);
    CHECK (c.getGreen() == 0x33u);
    CHECK (c.getBlue() == 0x44u);
    CHECK_FALSE (c.isOpaque());
    CHECK_FALSE (c.isTransparent());
    CHECK (gc::Colour().getARGB() == 0x00000000u);
    CHECK (gc::Colour().isTransparent());
    CHECK (gc::Colour (0xFF010203u).isOpaque());
    CHECK (gc::Colour (10, 20, 30) == gc::Colour (0xFF0A141Eu));
    CHECK (gc::Colour (10, 20, 30) != gc::Colour (10, 20, 31));
    CHECK (gc::Colour (10, 20, 30, 128).getARGB() == 0x800A141Eu);
}

TEST_CASE ("colour: withAlpha byte and float clamping with half-up rounding")
{
    const gc::Colour c (0x33AABBCCu);
    CHECK (c.withAlpha (std::uint8_t (200)).getARGB() == 0xC8AABBCCu);
    CHECK (c.withAlpha (0.0f).getARGB() == 0x00AABBCCu);
    CHECK (c.withAlpha (1.0f).getARGB() == 0xFFAABBCCu);
    CHECK (c.withAlpha (-0.5f).isTransparent());
    CHECK (c.withAlpha (2.0f).isOpaque());
    CHECK (c.withAlpha (0.5f).getAlpha() == 128);
    CHECK (c.withAlpha (1.0f / 255.0f).getAlpha() == 1);
    CHECK (c.withAlpha (0.0f).getRed() == 0xAAu);
    CHECK (c.withAlpha (0.0f).getGreen() == 0xBBu);
    CHECK (c.withAlpha (0.0f).getBlue() == 0xCCu);
}

TEST_CASE ("colour: contrasting blends towards white/black and preserves alpha")
{
    CHECK (gc::Colour (0xFF000000u).luminance() == 0);
    CHECK (gc::Colour (0xFFFFFFFFu).luminance() == 255);
    CHECK (gc::Colour (0xFF0000FFu).luminance() == 29); // (114 + 500) / 1000

    const gc::Colour dark = gc::Colour (0x80000000u).contrasting (0.5f);
    CHECK (dark.getRed() == 128);
    CHECK (dark.getGreen() == 128);
    CHECK (dark.getBlue() == 128);
    CHECK (dark.getAlpha() == 0x80u);

    const gc::Colour light = gc::Colour (0xFFFFFFFFu).contrasting (0.5f);
    CHECK (light.getRed() == 127);
    CHECK (light.getGreen() == 127);
    CHECK (light.getBlue() == 127);
    CHECK (light.getAlpha() == 255);

    CHECK (gc::Colour (0xFF000000u).contrasting (0.0f) == gc::Colour (0xFF000000u));
    CHECK (gc::Colour (0xFFFFFFFFu).contrasting (1.0f) == gc::Colour (0xFF000000u));
    CHECK (gc::Colour (0xFF000000u).contrasting (1.0f) == gc::Colour (0xFFFFFFFFu));
    CHECK (gc::Colour::contrasting (gc::Colour (0xFF101010u), gc::Colour (0xFF303030u)) == gc::Colour (0xFFFFFFFFu));
    CHECK (gc::Colour::contrasting (gc::Colour (0xFFE0E0E0u), gc::Colour (0xFFFFFFFFu)) == gc::Colour (0xFF000000u));
    CHECK (gc::Colour::contrasting (gc::Colour (0xFF000000u), gc::Colour (0xFFFFFFFFu)) == gc::Colour (0xFFFFFFFFu));
}

// --- Geometry and Justification (8) ---------------------------------------

TEST_CASE ("geometry: Point accessors, arithmetic, translation, distance and conversion")
{
    gc::Point<float> p (1.5f, -2.5f);
    CHECK (p.getX() == doctest::Approx (1.5f));
    CHECK (p.getY() == doctest::Approx (-2.5f));
    CHECK (p.translated (2.0f, 3.0f) == gc::Point<float> (3.5f, 0.5f));
    CHECK (p + gc::Point<float> (0.5f, 0.5f) == gc::Point<float> (2.0f, -2.0f));
    CHECK (p - gc::Point<float> (0.5f, 0.5f) == gc::Point<float> (1.0f, -3.0f));
    CHECK (p.toInt() == gc::Point<int> (1, -2));
    CHECK (gc::Point<int> (3, 4).toFloat() == gc::Point<float> (3.0f, 4.0f));
    CHECK (gc::Point<int> (0, 0).getDistanceFrom (gc::Point<int> (3, 4)) == doctest::Approx (5.0f));
    CHECK (p != gc::Point<float> (1.5f, 2.5f));
    p.setX (7.0f);
    p.setY (8.0f);
    CHECK (p == gc::Point<float> (7.0f, 8.0f));
}

TEST_CASE ("geometry: Rect accessors, centre, corners and with* mutations")
{
    const gc::Rect<int> r (10, 20, 30, 40);
    CHECK (r.getX() == 10);
    CHECK (r.getY() == 20);
    CHECK (r.getWidth() == 30);
    CHECK (r.getHeight() == 40);
    CHECK (r.getRight() == 40);
    CHECK (r.getBottom() == 60);
    CHECK (r.getCentreX() == 25); // integer division: x + w / 2
    CHECK (r.getCentreY() == 40);
    CHECK (r.getCentre() == gc::Point<int> (25, 40));
    CHECK (r.getTopLeft() == gc::Point<int> (10, 20));
    CHECK (r.getTopRight() == gc::Point<int> (40, 20));
    CHECK (r.getBottomLeft() == gc::Point<int> (10, 60));
    CHECK (r.getBottomRight() == gc::Point<int> (40, 60));
    CHECK (gc::Rect<int>::fromXYWH (10, 20, 30, 40) == r);
    CHECK (r.withX (1) == gc::Rect<int> (1, 20, 30, 40));
    CHECK (r.withY (2) == gc::Rect<int> (10, 2, 30, 40));
    CHECK (r.withWidth (3) == gc::Rect<int> (10, 20, 3, 40));
    CHECK (r.withHeight (4) == gc::Rect<int> (10, 20, 30, 4));
    CHECK (r.withBottom (50) == gc::Rect<int> (10, 20, 30, 30));
    CHECK (r.translated (5, -5) == gc::Rect<int> (15, 15, 30, 40));
    CHECK (r.withSizeKeepingCentre (20, 20) == gc::Rect<int> (15, 30, 20, 20));
    CHECK (gc::Rect<float> (1.5f, 2.5f, 3.5f, 4.5f).toInt() == gc::Rect<int> (1, 2, 3, 4));
    CHECK (r.toFloat() == gc::Rect<float> (10.0f, 20.0f, 30.0f, 40.0f));
    gc::Rect<int> mutableRect = r;
    mutableRect.setWidth (9);
    CHECK (mutableRect.getWidth() == 9);
    CHECK (mutableRect != r);
}

TEST_CASE ("geometry: Rect contains point and rect with half-open bounds")
{
    const gc::Rect<int> r (10, 20, 30, 40);
    CHECK (r.contains (gc::Point<int> (10, 20)));
    CHECK (r.contains (gc::Point<int> (39, 59)));
    CHECK_FALSE (r.contains (gc::Point<int> (40, 59)));
    CHECK_FALSE (r.contains (gc::Point<int> (39, 60)));
    CHECK_FALSE (r.contains (gc::Point<int> (9, 20)));
    CHECK (r.contains (r));
    CHECK (r.contains (gc::Rect<int> (10, 20, 29, 39)));
    CHECK_FALSE (r.contains (gc::Rect<int> (9, 20, 30, 40)));
    CHECK_FALSE (r.contains (gc::Rect<int> (10, 20, 31, 40)));
    CHECK (gc::Rect<int>().isEmpty());
    CHECK (gc::Rect<int> (0, 0, 0, 5).isEmpty());
    CHECK (gc::Rect<int> (0, 0, 5, -1).isEmpty());
}

TEST_CASE ("geometry: Rect intersects and getIntersection including disjoint")
{
    const gc::Rect<int> a (0, 0, 10, 10);
    CHECK (a.intersects (gc::Rect<int> (5, 5, 10, 10)));
    CHECK (a.getIntersection (gc::Rect<int> (5, 5, 10, 10)) == gc::Rect<int> (5, 5, 5, 5));
    CHECK (a.getIntersection (gc::Rect<int> (2, 3, 4, 5)) == gc::Rect<int> (2, 3, 4, 5));
    CHECK_FALSE (a.intersects (gc::Rect<int> (10, 0, 10, 10)));
    CHECK_FALSE (a.intersects (gc::Rect<int> (0, 10, 10, 10)));
    CHECK (a.getIntersection (gc::Rect<int> (10, 0, 10, 10)).isEmpty());
    CHECK (a.getIntersection (gc::Rect<int> (100, 100, 5, 5)) == gc::Rect<int>());
}

TEST_CASE ("geometry: Rect reduced may go negative and trimmed variants")
{
    const gc::Rect<int> r (10, 20, 30, 40);
    CHECK (r.reduced (4) == gc::Rect<int> (14, 24, 22, 32));
    CHECK (r.reduced (3, 5) == gc::Rect<int> (13, 25, 24, 30));
    CHECK (r.reduced (20).isEmpty());
    CHECK (r.reduced (20).getWidth() == -10);
    CHECK (r.withTrimmedTop (5) == gc::Rect<int> (10, 25, 30, 35));
    CHECK (r.withTrimmedBottom (5) == gc::Rect<int> (10, 20, 30, 35));
    CHECK (r.withTrimmedLeft (3) == gc::Rect<int> (13, 20, 27, 40));
    CHECK (r.withTrimmedRight (3) == gc::Rect<int> (10, 20, 27, 40));
}

TEST_CASE ("geometry: Rect removeFrom* returns the strip and shrinks in place")
{
    gc::Rect<int> r (10, 20, 30, 40);
    CHECK (r.removeFromTop (10) == gc::Rect<int> (10, 20, 30, 10));
    CHECK (r == gc::Rect<int> (10, 30, 30, 30));
    CHECK (r.removeFromLeft (4) == gc::Rect<int> (10, 30, 4, 30));
    CHECK (r == gc::Rect<int> (14, 30, 26, 30));
    CHECK (r.removeFromRight (6) == gc::Rect<int> (34, 30, 6, 30));
    CHECK (r == gc::Rect<int> (14, 30, 20, 30));
    CHECK (r.removeFromBottom (5) == gc::Rect<int> (14, 55, 20, 5));
    CHECK (r == gc::Rect<int> (14, 30, 20, 25));
    CHECK (r.removeFromTop (100) == gc::Rect<int> (14, 30, 20, 25));
    CHECK (r.isEmpty());
}

TEST_CASE ("geometry: LineSeg start, end and length")
{
    const gc::LineSeg<float> line (gc::Point<float> (0.0f, 0.0f), gc::Point<float> (3.0f, 4.0f));
    CHECK (line.getStart() == gc::Point<float> (0.0f, 0.0f));
    CHECK (line.getEnd() == gc::Point<float> (3.0f, 4.0f));
    CHECK (line.getLength() == doctest::Approx (5.0f));
}

TEST_CASE ("justification: flag masks, testFlags and the seven composition constants")
{
    CHECK (gc::Justification (gc::Justification::left | gc::Justification::top).testFlags (gc::Justification::left));
    CHECK (gc::Justification (gc::Justification::left | gc::Justification::top).testFlags (gc::Justification::top));
    CHECK_FALSE (gc::Justification (gc::Justification::left).testFlags (gc::Justification::right));
    CHECK (gc::Justification().getFlags() == 0);
    CHECK (gc::Justification (gc::Justification::horizontallyCentred).getFlags() == 4);
    CHECK (gc::Justification::centred.getFlags() == (gc::Justification::horizontallyCentred | gc::Justification::verticallyCentred));
    CHECK (gc::Justification::centredLeft.getFlags() == (gc::Justification::left | gc::Justification::verticallyCentred));
    CHECK (gc::Justification::centredRight.getFlags() == (gc::Justification::right | gc::Justification::verticallyCentred));
    CHECK (gc::Justification::topLeft.getFlags() == (gc::Justification::left | gc::Justification::top));
    CHECK (gc::Justification::topRight.getFlags() == (gc::Justification::right | gc::Justification::top));
    CHECK (gc::Justification::bottomLeft.getFlags() == (gc::Justification::left | gc::Justification::bottom));
    CHECK (gc::Justification::bottomRight.getFlags() == (gc::Justification::right | gc::Justification::bottom));
}

// --- Image and Canvas (6) -------------------------------------------------

TEST_CASE ("image: size, pixels, clear and out-of-range reads")
{
    gc::Image image (8, 6);
    CHECK (image.getWidth() == 8);
    CHECK (image.getHeight() == 6);
    REQUIRE (image.pixels() != nullptr);
    for (int y = 0; y < 6; ++y)
    {
        for (int x = 0; x < 8; ++x)
        {
            CHECK (image.getPixelAt (x, y) == gc::Colour());
        }
    }
    image.setPixelAt (2, 3, gc::Colour (0xFF112233u));
    CHECK (image.getPixelAt (2, 3).getARGB() == 0xFF112233u);
    CHECK (image.pixels()[3 * 8 + 2] == 0xFF112233u);
    image.setPixelAt (-1, 0, gc::Colour (kRed));
    image.setPixelAt (8, 0, gc::Colour (kRed));
    CHECK (image.getPixelAt (-1, 0) == gc::Colour());
    CHECK (image.getPixelAt (8, 0) == gc::Colour());
    image.clear (gc::Colour (0xFFAABBCCu));
    CHECK (image.getPixelAt (0, 0).getARGB() == 0xFFAABBCCu);
    CHECK (image.getPixelAt (7, 5).getARGB() == 0xFFAABBCCu);
}

TEST_CASE ("image: copy and assignment own independent pixels")
{
    gc::Image a (4, 3);
    a.setPixelAt (1, 1, gc::Colour (kRed));
    gc::Image b (a);
    CHECK (b.getPixelAt (1, 1).getARGB() == kRed);
    b.setPixelAt (1, 1, gc::Colour (kBlue));
    CHECK (a.getPixelAt (1, 1).getARGB() == kRed);
    CHECK (b.getPixelAt (1, 1).getARGB() == kBlue);
    gc::Image c (1, 1);
    c = a;
    CHECK (c.getWidth() == 4);
    CHECK (c.getPixelAt (1, 1).getARGB() == kRed);
    c.setPixelAt (1, 1, gc::Colour (kBlue));
    CHECK (a.getPixelAt (1, 1).getARGB() == kRed);
}

TEST_CASE ("canvas: setTarget and view describe external pixel storage")
{
    std::vector<std::uint32_t> buffer (4 * 3, 0u);
    gc::Canvas canvas;
    canvas.setTarget (buffer.data(), 4, 3);
    CHECK (canvas.width() == 4);
    CHECK (canvas.height() == 3);
    CHECK (canvas.pixels() == buffer.data());
    CHECK (canvas.view().pixels == buffer.data());
    CHECK (canvas.view().width == 4);
    CHECK (canvas.view().height == 3);
    canvas.clear (0xFF010203u);
    CHECK (buffer[0] == 0xFF010203u);
    CHECK (buffer[11] == 0xFF010203u);
    CHECK (canvas.dirtyRect() == gc::Rect<int> (0, 0, 4, 3));
}

TEST_CASE ("canvas: dirty rect is the union of writes and resetDirty clears it")
{
    gc::Image image (20, 20);
    gc::Graphics g (image);
    g.setColour (gc::Colour (kRed));
    image.canvas().resetDirty();
    g.fillRect (2, 3, 4, 5);
    CHECK (image.canvas().dirtyRect() == gc::Rect<int> (2, 3, 4, 5));
    g.fillRect (10, 12, 3, 4);
    CHECK (image.canvas().dirtyRect() == gc::Rect<int> (2, 3, 11, 13));
    image.canvas().resetDirty();
    CHECK (image.canvas().dirtyRect().isEmpty());
}

TEST_CASE ("canvas: base clip, reduceClip, saveClip and restoreClip")
{
    gc::Canvas canvas (8, 8);
    canvas.setBaseClip (gc::Rect<int> (0, 0, 8, 8));
    CHECK (canvas.currentClip() == gc::Rect<int> (0, 0, 8, 8));
    CHECK (canvas.reduceClip (gc::Rect<int> (2, 2, 10, 10)));
    CHECK (canvas.currentClip() == gc::Rect<int> (2, 2, 6, 6));
    canvas.saveClip();
    CHECK (canvas.reduceClip (gc::Rect<int> (4, 4, 2, 2)));
    CHECK (canvas.currentClip() == gc::Rect<int> (4, 4, 2, 2));
    canvas.restoreClip();
    CHECK (canvas.currentClip() == gc::Rect<int> (2, 2, 6, 6));
    CHECK_FALSE (canvas.reduceClip (gc::Rect<int> (100, 100, 2, 2)));
    CHECK (canvas.currentClip().isEmpty());
    canvas.restoreClip();
    CHECK (canvas.currentClip() == gc::Rect<int> (2, 2, 6, 6));
    canvas.restoreClip();
    CHECK (canvas.currentClip() == gc::Rect<int> (2, 2, 6, 6)); // depth 1 restore is a no-op
    canvas.restoreClip();
    CHECK (canvas.currentClip() == gc::Rect<int> (0, 0, 8, 8));
}

TEST_CASE ("canvas: opaque fill and alpha 128 blend use the pinned floor formula")
{
    gc::Image image (4, 2);
    gc::Graphics g (image);
    // White at alpha 128 over TRANSPARENT black gives 0x80808080; over
    // OPAQUE black the same floor-division blend gives 0xFF808080 (a=128,
    // inv=127, outA = 128 + (255 * 127) / 255 = 255).
    g.setColour (gc::Colour (0x80FFFFFFu));
    g.fillRect (0, 0, 1, 1);
    CHECK (image.getPixelAt (0, 0).getARGB() == 0x80808080u);
    g.fillAll (gc::Colour (kBlack));
    g.fillRect (0, 0, 1, 1);
    CHECK (image.getPixelAt (0, 0).getARGB() == 0xFF808080u);
    g.fillRect (1, 0, 1, 1);
    CHECK (image.getPixelAt (1, 0).getARGB() == 0xFF808080u);
    CHECK (image.getPixelAt (2, 0).getARGB() == kBlack);
    g.setColour (gc::Colour (0xFFFF0000u));
    g.fillRect (2, 0, 1, 1);
    CHECK (image.getPixelAt (2, 0).getARGB() == kRed); // opaque source is exact
    g.setColour (gc::Colour (0x00FFFFFFu));
    g.fillRect (3, 0, 1, 1);
    CHECK (image.getPixelAt (3, 0).getARGB() == kBlack); // zero alpha leaves dst
    CHECK (image.getPixelAt (0, 1).getARGB() == kBlack);
}

// --- Graphics shapes (7) --------------------------------------------------

TEST_CASE ("graphics: default colour/font, fillAll and integer fillRect")
{
    gc::Image image (10, 8);
    gc::Graphics g (image);
    CHECK (g.getColour() == gc::Colour (0xFF000000u));
    CHECK (g.getCurrentFont() == gc::Font());
    g.fillRect (0, 0, 10, 8);
    CHECK (image.getPixelAt (0, 0).getARGB() == kBlack);
    CHECK (image.getPixelAt (9, 7).getARGB() == kBlack);
    g.setColour (gc::Colour (kRed));
    CHECK (g.getColour() == gc::Colour (kRed));
    g.fillAll (gc::Colour (kBlue));
    CHECK (image.getPixelAt (0, 0).getARGB() == kBlue);
    CHECK (image.getPixelAt (9, 7).getARGB() == kBlue);
    g.fillRect (2, 1, 3, 4);
    g.fillRect (gc::Rect<int> (6, 5, 2, 2));
    CHECK (image.getPixelAt (2, 1).getARGB() == kRed);
    CHECK (image.getPixelAt (4, 4).getARGB() == kRed);
    CHECK (image.getPixelAt (5, 4).getARGB() == kBlue);
    CHECK (image.getPixelAt (7, 6).getARGB() == kRed);
    CHECK (image.getPixelAt (8, 6).getARGB() == kBlue);
    g.fillRect (0, 0, 0, 5);
    g.fillRect (0, 0, 5, 0);
    CHECK (image.getPixelAt (0, 0).getARGB() == kBlue); // zero-size fills are no-ops
}

TEST_CASE ("graphics: float fillRect rounds each edge half up")
{
    gc::Image image (6, 3);
    gc::Graphics g (image);
    g.setColour (gc::Colour (kRed));
    g.fillRect (gc::Rect<float> (0.5f, 0.0f, 2.5f, 1.0f));
    CHECK (image.getPixelAt (0, 0) == gc::Colour());
    CHECK (image.getPixelAt (1, 0).getARGB() == kRed);
    CHECK (image.getPixelAt (2, 0).getARGB() == kRed);
    CHECK (image.getPixelAt (3, 0) == gc::Colour());
    CHECK (image.getPixelAt (1, 1) == gc::Colour());

    g.fillRect (gc::Rect<float> (0.49f, 1.0f, 2.5f, 1.0f));
    CHECK (image.getPixelAt (0, 1).getARGB() == kRed);
    CHECK (image.getPixelAt (1, 1).getARGB() == kRed);
    CHECK (image.getPixelAt (2, 1).getARGB() == kRed);
    CHECK (image.getPixelAt (3, 1) == gc::Colour());
}

TEST_CASE ("graphics: drawRect paints only the outer one-pixel ring")
{
    gc::Image image (16, 12);
    gc::Graphics g (image);
    g.setColour (gc::Colour (kRed));
    g.drawRect (gc::Rect<int> (2, 3, 10, 6), 1);
    for (int y = 3; y <= 8; ++y)
    {
        CHECK (image.getPixelAt (2, y).getARGB() == kRed);
        CHECK (image.getPixelAt (11, y).getARGB() == kRed);
    }
    for (int x = 2; x <= 11; ++x)
    {
        CHECK (image.getPixelAt (x, 3).getARGB() == kRed);
        CHECK (image.getPixelAt (x, 8).getARGB() == kRed);
    }
    for (int y = 4; y <= 7; ++y)
    {
        for (int x = 3; x <= 10; ++x)
        {
            CHECK (image.getPixelAt (x, y) == gc::Colour());
        }
    }
    CHECK (image.getPixelAt (1, 3) == gc::Colour());
    CHECK (image.getPixelAt (12, 3) == gc::Colour());
    CHECK (image.getPixelAt (2, 2) == gc::Colour());
    CHECK (image.getPixelAt (2, 9) == gc::Colour());
}

TEST_CASE ("graphics: drawRect thickness 2 and narrow rects")
{
    gc::Image image (16, 12);
    gc::Graphics g (image);
    g.setColour (gc::Colour (kRed));
    g.drawRect (gc::Rect<int> (2, 3, 10, 6), 2);
    for (int y = 3; y <= 8; ++y)
    {
        CHECK (image.getPixelAt (2, y).getARGB() == kRed);
        CHECK (image.getPixelAt (3, y).getARGB() == kRed);
        CHECK (image.getPixelAt (10, y).getARGB() == kRed);
        CHECK (image.getPixelAt (11, y).getARGB() == kRed);
    }
    for (int y = 5; y <= 6; ++y)
    {
        for (int x = 4; x <= 9; ++x)
        {
            CHECK (image.getPixelAt (x, y) == gc::Colour());
        }
    }
    gc::Image small (8, 8);
    gc::Graphics sg (small);
    sg.setColour (gc::Colour (kBlue));
    sg.drawRect (gc::Rect<int> (2, 3, 3, 5), 2); // w < 2 * t fills whole rect
    CHECK (small.getPixelAt (2, 3).getARGB() == kBlue);
    CHECK (small.getPixelAt (4, 7).getARGB() == kBlue);
    CHECK (small.getPixelAt (5, 3) == gc::Colour());
    sg.drawRect (gc::Rect<float> (0.5f, 0.5f, 2.0f, 2.0f), 1.0f);
    CHECK (small.getPixelAt (1, 1).getARGB() == kBlue);
    CHECK (small.getPixelAt (2, 2).getARGB() == kBlue);
}

TEST_CASE ("graphics: horizontal drawLine coverage at y=10.5 and y=10.0")
{
    gc::Image image (24, 14);
    gc::Graphics g (image);
    g.setColour (gc::Colour (kRed));
    g.drawLine (0.0f, 10.5f, 20.0f, 10.5f, 1.0f);
    for (int x = 0; x < 20; ++x)
    {
        CHECK (image.getPixelAt (x, 10).getARGB() == kRed);
        CHECK (image.getPixelAt (x, 9) == gc::Colour());
        CHECK (image.getPixelAt (x, 11) == gc::Colour());
    }
    CHECK (image.getPixelAt (20, 10) == gc::Colour());

    gc::Image split (24, 14);
    gc::Graphics sg (split);
    sg.setColour (gc::Colour (kRed));
    sg.drawLine (gc::LineSeg<float> (gc::Point<float> (0.0f, 10.0f), gc::Point<float> (20.0f, 10.0f)), 1.0f);
    for (int x = 0; x < 20; ++x)
    {
        CHECK (split.getPixelAt (x, 9).getRed() >= 120);
        CHECK (split.getPixelAt (x, 9).getRed() <= 135);
        CHECK (split.getPixelAt (x, 10).getRed() >= 120);
        CHECK (split.getPixelAt (x, 10).getRed() <= 135);
        CHECK (split.getPixelAt (x, 9).getRed() + split.getPixelAt (x, 10).getRed() >= 250);
        CHECK (split.getPixelAt (x, 8) == gc::Colour());
        CHECK (split.getPixelAt (x, 11) == gc::Colour());
    }
}

TEST_CASE ("graphics: vertical thickness 2 line and drawVerticalLine")
{
    gc::Image image (12, 20);
    gc::Graphics g (image);
    g.setColour (gc::Colour (kRed));
    g.drawLine (10.0f, 0.0f, 10.0f, 20.0f, 2.0f);
    for (int y = 0; y < 20; ++y)
    {
        CHECK (image.getPixelAt (9, y).getARGB() == kRed);
        CHECK (image.getPixelAt (10, y).getARGB() == kRed);
        CHECK (image.getPixelAt (8, y) == gc::Colour());
        CHECK (image.getPixelAt (11, y) == gc::Colour());
    }
    gc::Image vertical (8, 8);
    gc::Graphics vg (vertical);
    vg.setColour (gc::Colour (kBlue));
    vg.drawVerticalLine (3, 2.0f, 6.0f);
    CHECK (vertical.getPixelAt (3, 1) == gc::Colour());
    for (int y = 2; y <= 5; ++y)
    {
        CHECK (vertical.getPixelAt (3, y).getARGB() == kBlue);
        CHECK (vertical.getPixelAt (2, y) == gc::Colour());
        CHECK (vertical.getPixelAt (4, y) == gc::Colour());
    }
    CHECK (vertical.getPixelAt (3, 6) == gc::Colour());
}

TEST_CASE ("graphics: drawDashedLine patterns, default overload and startDashIndex")
{
    const gc::LineSeg<float> line (gc::Point<float> (0.0f, 10.5f), gc::Point<float> (20.0f, 10.5f));
    gc::Image image (22, 12);
    gc::Graphics g (image);
    g.setColour (gc::Colour (kRed));
    const float dashes[2] = { 5.0f, 3.0f };
    g.drawDashedLine (line, dashes, 2, 1.0f);
    for (int x : { 0, 1, 2, 3, 4, 8, 9, 10, 11, 12, 16, 17, 18, 19 })
    {
        CHECK (image.getPixelAt (x, 10).getARGB() == kRed);
    }
    for (int x : { 5, 6, 7, 13, 14, 15, 20 })
    {
        CHECK (image.getPixelAt (x, 10) == gc::Colour());
    }

    gc::Image def (22, 12);
    gc::Graphics dg (def);
    dg.setColour (gc::Colour (kRed));
    dg.drawDashedLine (line);
    for (int x : { 0, 1, 2, 3, 8, 9, 10, 11, 16, 17, 18, 19 })
    {
        CHECK (def.getPixelAt (x, 10).getARGB() == kRed);
    }
    for (int x : { 4, 5, 6, 7, 12, 13, 14, 15 })
    {
        CHECK (def.getPixelAt (x, 10) == gc::Colour());
    }

    gc::Image shifted (22, 12);
    gc::Graphics sg (shifted);
    sg.setColour (gc::Colour (kRed));
    sg.drawDashedLine (line, dashes, 2, 1.0f, 1);
    CHECK (shifted.getPixelAt (0, 10) == gc::Colour());
    CHECK (shifted.getPixelAt (1, 10) == gc::Colour());
    CHECK (shifted.getPixelAt (4, 10).getARGB() == kRed);
    CHECK (shifted.getPixelAt (7, 10).getARGB() == kRed);
    CHECK (shifted.getPixelAt (8, 10) == gc::Colour());
}

// --- Graphics state, clip and transform (4) -------------------------------

TEST_CASE ("graphics: reduceClipRegion intersects twice and disjoint stops painting")
{
    gc::Image image (20, 12);
    image.clear (gc::Colour (kWhite));
    gc::Graphics g (image);
    REQUIRE (g.reduceClipRegion (gc::Rect<int> (2, 2, 8, 8)));
    REQUIRE (g.reduceClipRegion (gc::Rect<int> (6, 2, 8, 8)));
    g.setColour (gc::Colour (kRed));
    g.fillRect (gc::Rect<int> (0, 0, 20, 12));
    for (int y = 0; y < 12; ++y)
    {
        for (int x = 0; x < 20; ++x)
        {
            const bool inside = x >= 6 && x < 10 && y >= 2 && y < 10;
            CHECK (image.getPixelAt (x, y).getARGB() == (inside ? kRed : kWhite));
        }
    }
    CHECK_FALSE (g.reduceClipRegion (gc::Rect<int> (0, 0, 2, 2)));
    image.clear (gc::Colour (kWhite));
    g.fillRect (gc::Rect<int> (0, 0, 20, 12));
    for (int y = 0; y < 12; ++y)
    {
        for (int x = 0; x < 20; ++x)
        {
            CHECK (image.getPixelAt (x, y).getARGB() == kWhite);
        }
    }
}

TEST_CASE ("graphics: saveState/restoreState restores clip, colour and font")
{
    gc::Image image (16, 16);
    image.clear (gc::Colour (kWhite));
    gc::Graphics g (image);
    g.setColour (gc::Colour (kRed));
    g.setFont (gc::Font (20.0f));
    g.restoreState(); // empty stack is a no-op
    CHECK (g.getColour() == gc::Colour (kRed));
    CHECK (g.getCurrentFont() == gc::Font (20.0f));

    g.saveState();
    g.setColour (gc::Colour (kBlue));
    g.setFont (gc::Font (10.0f));
    REQUIRE (g.reduceClipRegion (gc::Rect<int> (4, 4, 8, 8)));
    g.fillRect (gc::Rect<int> (0, 0, 16, 16));
    CHECK (image.getPixelAt (0, 0).getARGB() == kWhite);
    CHECK (image.getPixelAt (4, 4).getARGB() == kBlue);
    CHECK (image.getPixelAt (11, 11).getARGB() == kBlue);
    CHECK (image.getPixelAt (12, 11).getARGB() == kWhite);

    g.restoreState();
    CHECK (g.getColour() == gc::Colour (kRed));
    CHECK (g.getCurrentFont() == gc::Font (20.0f));
    g.fillRect (gc::Rect<int> (0, 0, 16, 16));
    CHECK (image.getPixelAt (0, 0).getARGB() == kRed);
    CHECK (image.getPixelAt (15, 15).getARGB() == kRed);
}

TEST_CASE ("graphics: setScaleFactor 2 scales fills to device pixels")
{
    gc::Image image (20, 10);
    gc::Graphics g (image);
    g.setScaleFactor (2.0f);
    g.setColour (gc::Colour (kRed));
    g.fillRect (gc::Rect<int> (0, 0, 5, 3));
    for (int y = 0; y < 6; ++y)
    {
        for (int x = 0; x < 10; ++x)
        {
            CHECK (image.getPixelAt (x, y).getARGB() == kRed);
        }
    }
    CHECK (image.getPixelAt (10, 5) == gc::Colour());
    CHECK (image.getPixelAt (0, 6) == gc::Colour());
    g.setScaleFactor (1.0f);
}

TEST_CASE ("graphics: setOrigin offsets drawing in device pixels")
{
    gc::Image image (12, 10);
    gc::Graphics g (image);
    g.setOrigin (3, 2);
    g.setColour (gc::Colour (kBlue));
    g.fillRect (gc::Rect<int> (1, 1, 4, 2));
    CHECK (image.getPixelAt (3, 3) == gc::Colour());
    for (int y = 3; y <= 4; ++y)
    {
        for (int x = 4; x <= 7; ++x)
        {
            CHECK (image.getPixelAt (x, y).getARGB() == kBlue);
        }
    }
    CHECK (image.getPixelAt (8, 3) == gc::Colour());
    CHECK (image.getPixelAt (4, 5) == gc::Colour());
    g.setOrigin (0, 0);
}

// --- Font, TextCache and text drawing (17) --------------------------------

TEST_CASE ("font: default names, value type, style helpers and load report")
{
    REQUIRE (ensureFonts());
    CHECK (gc::Font::getDefaultSansSerifFontName() == gc::String ("Sans"));
    CHECK (gc::Font::getDefaultMonospacedFontName() == gc::String ("Mono"));
    const gc::Font f (14.0f);
    CHECK (f.getHeight() == doctest::Approx (14.0f));
    CHECK (f.getStyle() == gc::Font::Style::plain);
    CHECK_FALSE (f.isMonospace());
    CHECK (f.boldened().getStyle() == gc::Font::Style::bold);
    CHECK (f.boldened().getHeight() == doctest::Approx (14.0f));
    CHECK (f.withStyle (gc::Font::Style::plain) == f);
    CHECK (gc::Font (gc::String ("Mono"), 12.0f, gc::Font::Style::plain).isMonospace());
    CHECK_FALSE (gc::Font (gc::String ("Sans"), 12.0f, gc::Font::Style::bold).isMonospace());
    CHECK (f != gc::Font (15.0f));
    const std::string report = gc::Font::loadReport().stdString();
    CHECK (report.find ("sans plain: Verdana") != std::string::npos);
    CHECK (report.find ("sans bold: Verdana Bold") != std::string::npos);
    CHECK (report.find ("mono plain: Lucida Console") != std::string::npos);
    CHECK (report.find ("mono bold: Lucida Console") != std::string::npos);
}

TEST_CASE ("font: loadSystemFonts populates all four resolved faces")
{
    REQUIRE (gc::test::installTestFonts());
    CHECK (gc::Font::systemFontsLoaded());
    gc::TextCache& cache = gc::TextCache::instance();
    for (int face = gc::Font::sansPlain; face <= gc::Font::monoBold; ++face)
    {
        CHECK (cache.faceReady (face));
    }
    CHECK (gc::faceIdForFont (gc::Font (14.0f)) == gc::Font::sansPlain);
    CHECK (gc::faceIdForFont (gc::Font (14.0f, gc::Font::Style::bold)) == gc::Font::sansBold);
    CHECK (gc::faceIdForFont (gc::Font (gc::String ("Mono"), 14.0f, gc::Font::Style::plain)) == gc::Font::monoPlain);
    CHECK (gc::faceIdForFont (gc::Font (gc::String ("Mono"), 14.0f, gc::Font::Style::bold)) == gc::Font::monoBold);
}

TEST_CASE ("text: getStringWidthInt is the ceiling of getStringWidth")
{
    REQUIRE (ensureFonts());
    const gc::String text ("Grid Controller");
    for (float height : { 8.0f, 12.2f, 14.0f, 20.0f, 40.0f })
    {
        const gc::Font f (height);
        const float width = f.getStringWidth (text);
        CHECK (width > 0.0f);
        CHECK (f.getStringWidthInt (text) == static_cast<int> (std::ceil (width)));
    }
    CHECK (gc::Font (40.0f).getStringWidth (gc::String()) == doctest::Approx (0.0f));
    CHECK (gc::Font (40.0f).getStringWidthInt (gc::String()) == 0);
}

TEST_CASE ("text: width is monotonic in height and quantised to integer pixel heights")
{
    REQUIRE (ensureFonts());
    const gc::String text ("HHHH");
    float previous = 0.0f;
    for (float height : { 8.0f, 9.0f, 10.0f, 11.0f, 12.0f, 13.0f, 14.0f, 15.0f, 16.0f, 20.0f, 24.0f })
    {
        const float width = gc::Font (height).getStringWidth (text);
        CHECK (width >= previous);
        previous = width;
    }
    // pixelHeightForFont uses floor(height + 0.5), so 12.2 and 12.4 share 12 px,
    // while 12.6 and 12.9 share 13 px.
    CHECK (gc::Font (12.2f).getStringWidth (text) == doctest::Approx (gc::Font (12.4f).getStringWidth (text)));
    CHECK (gc::Font (12.6f).getStringWidth (text) == doctest::Approx (gc::Font (12.9f).getStringWidth (text)));
    CHECK (gc::Font (12.2f).getStringWidth (text) < gc::Font (12.6f).getStringWidth (text));
}

TEST_CASE ("text: ascent plus descent equals the rounded pixel height")
{
    REQUIRE (ensureFonts());
    for (float height : { 8.0f, 12.2f, 12.6f, 16.0f, 24.0f, 40.0f })
    {
        const gc::Font f (height);
        CHECK (f.getAscent() >= 0.0f);
        CHECK (f.getDescent() >= 0.0f);
        CHECK (f.getAscent() + f.getDescent() == static_cast<float> (std::max (1, roundHalfUp (height))));
    }
}

TEST_CASE ("text: kerning never increases pair width and monospace is fixed-width")
{
    REQUIRE (ensureFonts());
    const gc::Font f (48.0f);
    const float pair = f.getStringWidth (gc::String ("AV"));
    const float sum = f.getStringWidth (gc::String ("A")) + f.getStringWidth (gc::String ("V"));
    // Kerning from the font's kern table may be negative or zero for a given
    // pair; it must never widen the pair relative to the sum of advances.
    CHECK (pair <= sum + 0.001f);
    const gc::Font mono (gc::String ("Mono"), 20.0f, gc::Font::Style::plain);
    const float one = mono.getStringWidth (gc::String ("i"));
    CHECK (mono.getStringWidth (gc::String ("iiii")) == doctest::Approx (4.0f * one));
}

TEST_CASE ("text: TextCache glyph coverage is 8-bit and repeat measures do not regrow")
{
    REQUIRE (ensureFonts());
    gc::TextCache& cache = gc::TextCache::instance();
    const int face = gc::faceIdForFont (gc::Font (40.0f));
    REQUIRE (face >= 0);
    const std::size_t before = cache.glyphCount();
    const gc::TextCache::Glyph& g = cache.glyph (face, 40, U'H');
    CHECK (g.width > 0);
    CHECK (g.height > 0);
    CHECK (g.coverage.size() == static_cast<std::size_t> (g.width) * static_cast<std::size_t> (g.height));
    CHECK (*std::max_element (g.coverage.begin(), g.coverage.end()) == 255);
    for (const std::uint8_t byte : g.coverage)
    {
        CHECK (byte <= 255);
    }
    CHECK (cache.glyphCount() == before + 1);
    cache.glyph (face, 40, U'H');
    cache.measure (face, 40, gc::String ("H"));
    CHECK (cache.glyphCount() == before + 1); // measure() does not rasterise
    cache.clearGlyphs();
    CHECK (cache.glyphCount() == 0);
}

TEST_CASE ("text: black ink over white stays greyscale and opaque ink hits source exactly")
{
    REQUIRE (ensureFonts());
    gc::Image white (200, 80);
    white.clear (gc::Colour (kWhite));
    gc::Graphics g (white);
    g.setFont (gc::Font (40.0f));
    g.setColour (gc::Colour (kBlack));
    g.drawText (gc::String ("H"), gc::Rect<int> (0, 0, 200, 80), gc::Justification::topLeft);
    int greyCount = 0;
    for (int y = 0; y < 80; ++y)
    {
        for (int x = 0; x < 200; ++x)
        {
            const gc::Colour p = white.getPixelAt (x, y);
            if (p.getARGB() != kWhite)
            {
                ++greyCount;
                CHECK (p.getRed() == p.getGreen());
                CHECK (p.getGreen() == p.getBlue());
                CHECK (p.getAlpha() == 255);
                CHECK (p.getRed() <= 255);
            }
        }
    }
    CHECK (greyCount > 50);

    gc::Image tinted (200, 80);
    tinted.clear (gc::Colour (kBlue));
    gc::Graphics tg (tinted);
    tg.setFont (gc::Font (48.0f));
    tg.setColour (gc::Colour (kRed));
    tg.drawText (gc::String ("H"), gc::Rect<int> (0, 0, 200, 80), gc::Justification::topLeft);
    int exactInk = 0;
    int changed = 0;
    for (int y = 0; y < 80; ++y)
    {
        for (int x = 0; x < 200; ++x)
        {
            const gc::Colour p = tinted.getPixelAt (x, y);
            if (p.getARGB() != kBlue)
            {
                ++changed;
                // Blend of red (255,0,0) over blue (0,0,255): every channel stays
                // within [min(src,dst), max(src,dst)] and green stays zero.
                CHECK (p.getRed() >= 0);
                CHECK (p.getRed() <= 255);
                CHECK (p.getGreen() == 0);
                CHECK (p.getBlue() >= 0);
                CHECK (p.getBlue() <= 255);
                CHECK (p.getAlpha() == 255);
                if (p.getARGB() == kRed)
                {
                    ++exactInk;
                }
            }
        }
    }
    CHECK (changed > 50);
    CHECK (exactInk > 0); // at least one full-coverage (255) ink pixel
}

TEST_CASE ("text: topLeft H baseline box lies within [0, ascentPx]")
{
    REQUIRE (ensureFonts());
    const gc::Font f (40.0f);
    const int ascentPx = static_cast<int> (f.getAscent());
    gc::Image image (200, 80);
    image.clear (gc::Colour (kWhite));
    gc::Graphics g (image);
    g.setFont (f);
    g.setColour (gc::Colour (kBlack));
    g.drawText (gc::String ("H"), gc::Rect<int> (0, 0, 200, 80), gc::Justification::topLeft);
    const InkBounds ink = inkBounds (image, kWhite);
    REQUIRE (ink.any());
    CHECK (ink.minY >= 0);
    CHECK (ink.minY <= ascentPx);
    CHECK (ink.maxY <= ascentPx);
    CHECK (ink.maxY >= ascentPx - 6); // cap height reaches close to the baseline
}

TEST_CASE ("text: centred HHHH is symmetric within one pixel (AC2)")
{
    REQUIRE (ensureFonts());
    gc::Image image (400, 100);
    image.clear (gc::Colour (kWhite));
    gc::Graphics g (image);
    g.setFont (gc::Font (48.0f));
    g.setColour (gc::Colour (kBlack));
    const gc::Rect<int> box (0, 0, 400, 100);
    g.drawText (gc::String ("HHHH"), box, gc::Justification::centred);
    const InkBounds ink = inkBounds (image, kWhite);
    REQUIRE (ink.any());
    CHECK (std::fabs (ink.centreX() - 200.0f) <= 1.0f);
    CHECK (std::fabs (ink.centreY() - 50.0f) <= 1.0f);
}

TEST_CASE ("text: centredLeft and centredRight anchor to the box edges")
{
    REQUIRE (ensureFonts());
    gc::Image left (200, 80);
    left.clear (gc::Colour (kWhite));
    gc::Graphics lg (left);
    lg.setFont (gc::Font (40.0f));
    lg.setColour (gc::Colour (kBlack));
    lg.drawText (gc::String ("H"), gc::Rect<int> (10, 0, 180, 80), gc::Justification::centredLeft);
    const InkBounds li = inkBounds (left, kWhite);
    REQUIRE (li.any());
    CHECK (li.minX >= 10);
    CHECK (li.minX <= 16); // left side bearing may be a few pixels

    gc::Image right (200, 80);
    right.clear (gc::Colour (kWhite));
    gc::Graphics rg (right);
    rg.setFont (gc::Font (40.0f));
    rg.setColour (gc::Colour (kBlack));
    rg.drawText (gc::String ("H"), gc::Rect<int> (10, 0, 180, 80), gc::Justification::centredRight);
    const InkBounds ri = inkBounds (right, kWhite);
    REQUIRE (ri.any());
    CHECK (ri.maxX <= 189);
    CHECK (ri.maxX >= 182);
}

TEST_CASE ("text: four corner justifications place ink in the matching half")
{
    REQUIRE (ensureFonts());
    const gc::Rect<int> box (20, 20, 200, 100);
    const int splitX = box.getX() + box.getWidth() / 2;  // 120
    const int splitY = box.getY() + box.getHeight() / 2; // 70

    auto draw = [&] (gc::Justification justification)
    {
        gc::Image image (240, 140);
        image.clear (gc::Colour (kWhite));
        gc::Graphics g (image);
        g.setFont (gc::Font (40.0f));
        g.setColour (gc::Colour (kBlack));
        g.drawText (gc::String ("H"), box, justification);
        return inkBounds (image, kWhite);
    };

    const InkBounds tl = draw (gc::Justification::topLeft);
    REQUIRE (tl.any());
    CHECK (tl.minX >= box.getX());
    CHECK (tl.maxX < splitX);
    CHECK (tl.minY >= box.getY());
    CHECK (tl.maxY < splitY);

    const InkBounds tr = draw (gc::Justification::topRight);
    REQUIRE (tr.any());
    CHECK (tr.minX >= splitX);
    CHECK (tr.maxX <= box.getRight() - 1);
    CHECK (tr.minY >= box.getY());
    CHECK (tr.maxY < splitY);

    const InkBounds bl = draw (gc::Justification::bottomLeft);
    REQUIRE (bl.any());
    CHECK (bl.minX >= box.getX());
    CHECK (bl.maxX < splitX);
    CHECK (bl.minY >= splitY);
    CHECK (bl.maxY <= box.getBottom() - 1);

    const InkBounds br = draw (gc::Justification::bottomRight);
    REQUIRE (br.any());
    CHECK (br.minX >= splitX);
    CHECK (br.maxX <= box.getRight() - 1);
    CHECK (br.minY >= splitY);
    CHECK (br.maxY <= box.getBottom() - 1);
}

TEST_CASE ("text: seven-arg drawText equals the Rect<int> overload pixel-for-pixel")
{
    REQUIRE (ensureFonts());
    gc::Image a (160, 60);
    a.clear (gc::Colour (kWhite));
    gc::Graphics ga (a);
    ga.setFont (gc::Font (32.0f));
    ga.setColour (gc::Colour (kRed));
    ga.drawText (gc::String ("Grid"), gc::Rect<int> (10, 5, 120, 40), gc::Justification::centred, false);

    gc::Image b (160, 60);
    b.clear (gc::Colour (kWhite));
    gc::Graphics gb (b);
    gb.setFont (gc::Font (32.0f));
    gb.setColour (gc::Colour (kRed));
    gb.drawText (gc::String ("Grid"), 10, 5, 120, 40, gc::Justification::centred, false);

    for (int y = 0; y < 60; ++y)
    {
        for (int x = 0; x < 160; ++x)
        {
            REQUIRE (a.getPixelAt (x, y) == b.getPixelAt (x, y));
        }
    }
    CHECK (inkBounds (a, kWhite).any());
}

TEST_CASE ("text: ellipsis curtails ink to the box and a too-narrow box paints nothing")
{
    REQUIRE (ensureFonts());
    const gc::String wide ("MMMMMMMMMM");

    gc::Image image (80, 40);
    image.clear (gc::Colour (kWhite));
    gc::Graphics g (image);
    g.setFont (gc::Font (24.0f));
    g.setColour (gc::Colour (kBlack));
    g.drawText (wide, gc::Rect<int> (10, 0, 40, 40), gc::Justification::topLeft, true);
    const InkBounds ink = inkBounds (image, kWhite);
    REQUIRE (ink.any());
    CHECK (ink.maxX <= 49);
    CHECK (ink.width() <= 40);

    gc::Image tiny (40, 40);
    tiny.clear (gc::Colour (kWhite));
    gc::Graphics tg (tiny);
    tg.setFont (gc::Font (24.0f));
    tg.setColour (gc::Colour (kBlack));
    tg.drawText (wide, gc::Rect<int> (10, 0, 4, 40), gc::Justification::topLeft, true);
    CHECK_FALSE (inkBounds (tiny, kWhite).any()); // narrower than "..."

    tiny.clear (gc::Colour (kWhite));
    tg.drawText (wide, gc::Rect<int> (10, 0, 4, 40), gc::Justification::topLeft, false);
    const InkBounds plain = inkBounds (tiny, kWhite);
    CHECK (plain.maxX <= 13); // no ellipsis, still nothing at or beyond box.right
}

TEST_CASE ("text: drawFittedText is pixel-identical when the text fits and squeezes otherwise")
{
    REQUIRE (ensureFonts());
    auto renderFitted = [] (const gc::String& text, gc::Rect<int> box, float minScale)
    {
        gc::Image image (240, 60);
        image.clear (gc::Colour (kWhite));
        gc::Graphics g (image);
        g.setFont (gc::Font (24.0f));
        g.setColour (gc::Colour (kBlack));
        g.drawFittedText (text, box, gc::Justification::centredLeft, 1, minScale);
        return image;
    };
    auto renderPlain = [] (const gc::String& text, gc::Rect<int> box)
    {
        gc::Image image (240, 60);
        image.clear (gc::Colour (kWhite));
        gc::Graphics g (image);
        g.setFont (gc::Font (24.0f));
        g.setColour (gc::Colour (kBlack));
        g.drawText (text, box, gc::Justification::centredLeft);
        return image;
    };

    const gc::Rect<int> fitBox (10, 0, 200, 60);
    const gc::Image fitted = renderFitted (gc::String ("HH"), fitBox, 0.5f);
    const gc::Image plain = renderPlain (gc::String ("HH"), fitBox);
    for (int y = 0; y < 60; ++y)
    {
        for (int x = 0; x < 240; ++x)
        {
            REQUIRE (fitted.getPixelAt (x, y) == plain.getPixelAt (x, y));
        }
    }

    const gc::Rect<int> squeezeBox (10, 0, 120, 60);
    const gc::Image squeezed = renderFitted (gc::String ("WWWWWWWWWW"), squeezeBox, 0.5f);
    const InkBounds si = inkBounds (squeezed, kWhite);
    REQUIRE (si.any());
    CHECK (si.minX >= squeezeBox.getX());
    CHECK (si.maxX <= squeezeBox.getRight() - 1);
    CHECK (si.width() <= squeezeBox.getWidth());

    // Narrower than the compressed ellipsis itself: nothing paints.
    const gc::Image nothing = renderFitted (gc::String ("WWWWWWWWWW"), gc::Rect<int> (10, 0, 3, 60), 0.5f);
    CHECK_FALSE (inkBounds (nothing, kWhite).any());
}

TEST_CASE ("text: drawText is clipped by reduceClipRegion")
{
    REQUIRE (ensureFonts());
    gc::Image image (240, 80);
    image.clear (gc::Colour (kWhite));
    gc::Graphics g (image);
    REQUIRE (g.reduceClipRegion (gc::Rect<int> (40, 0, 30, 80)));
    g.setFont (gc::Font (40.0f));
    g.setColour (gc::Colour (kBlack));
    g.drawText (gc::String ("HHHH"), gc::Rect<int> (20, 0, 200, 80), gc::Justification::centredLeft);
    const InkBounds ink = inkBounds (image, kWhite);
    REQUIRE (ink.any());
    CHECK (ink.minX >= 40);
    CHECK (ink.maxX <= 69);
}

TEST_CASE ("graphics: story 47 drawText does not leak clip depth and restoreState restores the saved clip")
{
    REQUIRE (ensureFonts());
    gc::Image image (120, 60);
    image.clear (gc::Colour (kWhite));
    {
        gc::Graphics g (image);
        g.setColour (gc::Colour (kBlack));
        g.setFont (gc::Font (18.0f));
        g.saveState();
        REQUIRE (g.reduceClipRegion (gc::Rect<int> (10, 10, 40, 40)));
        g.drawText (gc::String ("TEXT"), gc::Rect<int> (0, 0, 120, 60), gc::Justification::centredLeft);
        CHECK (image.canvas().clipDepth() == 1);
        g.restoreState();
        CHECK (image.canvas().clipDepth() == 0);
        g.setColour (gc::Colour (kRed));
        g.fillRect (gc::Rect<int> (0, 0, 120, 60));
    }
    CHECK (image.getPixelAt (80, 5).getARGB() == kRed);
    CHECK (image.getPixelAt (115, 55).getARGB() == kRed);
}

TEST_CASE ("text: unloaded fonts paint nothing and re-install restores them")
{
    REQUIRE (ensureFonts());
    REQUIRE (gc::Font (40.0f).getStringWidthInt (gc::String ("H")) > 0);

    gc::Font::unloadSystemFonts();
    CHECK_FALSE (gc::Font::systemFontsLoaded());
    CHECK (gc::Font (40.0f).getStringWidth (gc::String ("H")) == doctest::Approx (0.0f));
    CHECK (gc::Font (40.0f).getStringWidthInt (gc::String ("H")) == 0);
    CHECK (gc::faceIdForFont (gc::Font (40.0f)) == -1);

    gc::Image image (100, 60);
    image.clear (gc::Colour (kWhite));
    gc::Graphics g (image);
    g.setFont (gc::Font (40.0f));
    g.setColour (gc::Colour (kBlack));
    g.drawText (gc::String ("H"), gc::Rect<int> (0, 0, 100, 60), gc::Justification::centred);
    CHECK_FALSE (inkBounds (image, kWhite).any());

    REQUIRE (gc::test::installTestFonts()); // restore for any subsequent case
    CHECK (gc::Font::systemFontsLoaded());
    CHECK (gc::Font (40.0f).getStringWidthInt (gc::String ("H")) > 0);
}

TEST_CASE ("geometry: story 47 Rect::withTop, translate and Point conversions")
{
    const gc::Rect<int> r (10, 20, 100, 40); // bottom 60
    const gc::Rect<int> top = r.withTop (30);
    CHECK (top == gc::Rect<int> (10, 30, 100, 30));
    CHECK (top.getBottom() == r.getBottom());

    gc::Rect<int> moved (1, 2, 3, 4);
    moved.translate (5, 6);
    CHECK (moved == gc::Rect<int> (6, 8, 3, 4));

    const gc::Point<int> ip (3, 4);
    const gc::Point<float> fp = ip;
    CHECK (fp == gc::Point<float> (3.0f, 4.0f));
    const gc::Point<int> back = gc::Point<float> (5.9f, 6.1f);
    CHECK (back == gc::Point<int> (5, 6));
}
}

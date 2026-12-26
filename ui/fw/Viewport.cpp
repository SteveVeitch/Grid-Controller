// Story 46 (Epic 3 P3): Viewport implementation.
#include "ui/fw/Viewport.h"

#include "ui/fw/Graphics.h"

#include <algorithm>
#include <cmath>

namespace gc
{
namespace
{
constexpr int kMinThumb = 44;
const Colour kTrackColour (0x20FFFFFFu);
const Colour kThumbColour (0x80FFFFFFu);
} // namespace

Viewport::Viewport() = default;

void Viewport::setViewedComponent (Component* component, bool deleteComponentWhenNoLongerNeeded)
{
    (void) deleteComponentWhenNoLongerNeeded; // never deletes (blueprint 1.2)

    if (viewed == component)
    {
        return;
    }
    if (viewed != nullptr)
    {
        removeChildComponent (*viewed);
    }
    viewed = component;
    if (viewed != nullptr)
    {
        addAndMakeVisible (*viewed);
    }
    viewY = std::clamp (viewY, 0, getMaximumScrollY());
    layoutViewed();
    repaint();
    notifyVisibleAreaChanged();
}

void Viewport::setScrollBarsShown (bool showVerticalScrollbar, bool showHorizontalScrollbar,
                                   bool allowVerticalScrollingWithoutScrollbar,
                                   bool allowHorizontalScrollingWithoutScrollbar)
{
    (void) showHorizontalScrollbar;
    (void) allowVerticalScrollingWithoutScrollbar;
    (void) allowHorizontalScrollingWithoutScrollbar;

    if (verticalShown == showVerticalScrollbar)
    {
        return;
    }
    verticalShown = showVerticalScrollbar;
    layoutViewed();
    repaint();
    notifyVisibleAreaChanged();
}

void Viewport::setScrollBarThickness (int thickness)
{
    const int clamped = std::max (0, thickness);
    if (barThickness == clamped)
    {
        return;
    }
    barThickness = clamped;
    layoutViewed();
    repaint();
    notifyVisibleAreaChanged();
}

void Viewport::setSingleStepSizes (int horizontalStep, int verticalStep)
{
    (void) horizontalStep;
    singleStepY = std::max (1, verticalStep);
}

int Viewport::getMaximumScrollY() const noexcept
{
    if (viewed == nullptr)
    {
        return 0;
    }
    return std::max (0, viewed->getHeight() - getHeight());
}

bool Viewport::scrollBarVisible() const noexcept
{
    return verticalShown && barThickness > 0 && getMaximumScrollY() > 0;
}

int Viewport::getMaximumVisibleWidth() const noexcept
{
    return std::max (0, getWidth() - (scrollBarVisible() ? barThickness : 0));
}

bool Viewport::canScrollVertically() const noexcept
{
    return verticalShown && getMaximumScrollY() > 0;
}

Rect<int> Viewport::getViewArea() const noexcept
{
    return Rect<int> (0, viewY, getMaximumVisibleWidth(), getHeight());
}

int Viewport::thumbHeight() const noexcept
{
    const int trackH = getHeight();
    if (trackH <= 0)
    {
        return 0;
    }
    if (viewed == nullptr || viewed->getHeight() <= 0)
    {
        return trackH;
    }
    const int minThumb = std::min (kMinThumb, trackH);
    const int proportional = static_cast<int> (std::lround (
        static_cast<double> (trackH) * static_cast<double> (getHeight())
        / static_cast<double> (viewed->getHeight())));
    return std::clamp (proportional, minThumb, trackH);
}

Rect<int> Viewport::getThumbBounds() const noexcept
{
    const int maxScroll = getMaximumScrollY();
    const int trackH = getHeight();
    if (! verticalShown || maxScroll <= 0 || trackH <= 0 || barThickness <= 0)
    {
        return Rect<int>();
    }
    const int thumbH = thumbHeight();
    const int span = std::max (0, trackH - thumbH);
    const int thumbTop = span > 0
        ? static_cast<int> (std::lround (static_cast<double> (span) * static_cast<double> (viewY)
                                         / static_cast<double> (maxScroll)))
        : 0;
    return Rect<int> (getWidth() - barThickness, thumbTop, barThickness, thumbH);
}

void Viewport::layoutViewed()
{
    if (viewed == nullptr)
    {
        return;
    }
    const int width = std::max (viewed->getWidth(), getMaximumVisibleWidth());
    inLayout = true;
    viewed->setBounds (Rect<int> (0, -viewY, width, viewed->getHeight()));
    inLayout = false;
}

void Viewport::notifyVisibleAreaChanged()
{
    const Rect<int> area = getViewArea();
    if (area == lastVisibleArea)
    {
        return;
    }
    lastVisibleArea = area;
    if (onVisibleAreaChanged)
    {
        onVisibleAreaChanged();
    }
}

void Viewport::childBoundsChanged (Component& child)
{
    if (&child != viewed || inLayout)
    {
        return;
    }
    viewY = std::clamp (viewY, 0, getMaximumScrollY());
    layoutViewed();
    repaint();
    notifyVisibleAreaChanged();
}

void Viewport::setViewPosition (int x, int y)
{
    (void) x; // vertical only
    setViewPositionY (y);
}

void Viewport::setViewPosition (Point<int> position)
{
    setViewPosition (position.x, position.y);
}

void Viewport::setViewPositionY (int y)
{
    const int clamped = std::clamp (y, 0, getMaximumScrollY());
    if (clamped == viewY)
    {
        return;
    }
    viewY = clamped;
    layoutViewed();
    repaint();
    notifyVisibleAreaChanged();
}

void Viewport::resized()
{
    viewY = std::clamp (viewY, 0, getMaximumScrollY());
    layoutViewed();
    repaint();
    notifyVisibleAreaChanged();
}

void Viewport::paintOverChildren (Graphics& graphics)
{
    if (! verticalShown || getMaximumScrollY() <= 0 || barThickness <= 0)
    {
        return;
    }
    const int trackX = getWidth() - barThickness;
    graphics.setColour (kTrackColour);
    graphics.fillRect (Rect<int> (trackX, 0, barThickness, getHeight()));
    graphics.setColour (kThumbColour);
    graphics.fillRect (getThumbBounds());
}

void Viewport::mouseDown (const MouseEvent& event)
{
    if (! verticalShown || getMaximumScrollY() <= 0 || barThickness <= 0)
    {
        return;
    }
    const int trackX = getWidth() - barThickness;
    if (event.position.x < static_cast<float> (trackX))
    {
        return;
    }

    const Rect<int> thumb = getThumbBounds();
    const int clickY = static_cast<int> (std::floor (event.position.y));
    if (clickY >= thumb.y && clickY < thumb.getBottom())
    {
        dragGrabOffset = clickY - thumb.y;
    }
    else
    {
        dragGrabOffset = thumb.h / 2;
    }
    draggingThumb = true;
    updateFromThumbTop (clickY - dragGrabOffset);
}

void Viewport::mouseDrag (const MouseEvent& event)
{
    if (! draggingThumb)
    {
        return;
    }
    updateFromThumbTop (static_cast<int> (std::floor (event.position.y)) - dragGrabOffset);
}

void Viewport::mouseUp (const MouseEvent&)
{
    draggingThumb = false;
}

void Viewport::updateFromThumbTop (int thumbTop)
{
    const int maxScroll = getMaximumScrollY();
    const int trackH = getHeight();
    const int thumbH = thumbHeight();
    const int span = trackH - thumbH;
    if (maxScroll <= 0 || span <= 0)
    {
        setViewPositionY (0);
        return;
    }
    const int clampedTop = std::clamp (thumbTop, 0, span);
    const int y = static_cast<int> (std::lround (static_cast<double> (maxScroll)
                                                 * static_cast<double> (clampedTop)
                                                 / static_cast<double> (span)));
    setViewPositionY (y);
}

void Viewport::mouseWheelMove (const MouseEvent&, const MouseWheelDetails& details)
{
    const int delta = static_cast<int> (std::lround (static_cast<double> (details.deltaY)
                                                     * static_cast<double> (singleStepY)));
    setViewPositionY (viewY - delta);
}
} // namespace gc

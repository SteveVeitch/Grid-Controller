// Story 46 (Epic 3 P3): vertical-only viewport widget (D46-d, blueprint 1.2).
// 44 px thumb, thumb drag on both platforms, wheel on Windows; no
// drag-to-scroll. The viewed component is referenced, never deleted.
#pragma once

#include "ui/fw/Component.h"

#include <functional>

namespace gc
{
class Viewport final : public Component
{
public:
    enum class ScrollOnDragMode
    {
        never
    };

    Viewport();
    ~Viewport() override = default;

    void setViewedComponent (Component* component,
                             bool deleteComponentWhenNoLongerNeeded = false);
    Component* getViewedComponent() const noexcept { return viewed; }

    void setScrollBarsShown (bool showVerticalScrollbar,
                             bool showHorizontalScrollbar,
                             bool allowVerticalScrollingWithoutScrollbar = true,
                             bool allowHorizontalScrollingWithoutScrollbar = true);
    void setScrollBarThickness (int thickness);
    int getScrollBarThickness() const noexcept { return barThickness; }
    void setSingleStepSizes (int horizontalStep, int verticalStep);
    int getSingleStepSizeY() const noexcept { return singleStepY; }
    void setScrollOnDragMode (ScrollOnDragMode /*mode*/) noexcept {}

    Rect<int> getViewArea() const noexcept;
    int getMaximumVisibleWidth() const noexcept;
    int getMaximumVisibleHeight() const noexcept { return getHeight(); }
    int getVisibleAreaHeight() const noexcept { return getHeight(); }
    int getViewPositionY() const noexcept { return viewY; }
    int getMaximumScrollY() const noexcept;
    void setViewPosition (int x, int y);
    void setViewPositionY (int y);
    void setViewPosition (Point<int> position);
    bool canScrollHorizontally() const noexcept { return false; }
    bool canScrollVertically() const noexcept;
    Rect<int> getThumbBounds() const noexcept;

    std::function<void()> onVisibleAreaChanged;

    void resized() override;
    void childBoundsChanged (Component& child) override;
    void paintOverChildren (Graphics&) override;
    void mouseDown (const MouseEvent&) override;
    void mouseDrag (const MouseEvent&) override;
    void mouseUp (const MouseEvent&) override;
    void mouseWheelMove (const MouseEvent&, const MouseWheelDetails&) override;

private:
    int thumbHeight() const noexcept;
    bool scrollBarVisible() const noexcept;
    void layoutViewed();
    void updateFromThumbTop (int thumbTop);
    void notifyVisibleAreaChanged();

    Component* viewed = nullptr;
    bool verticalShown = true;
    int barThickness = 44;
    int singleStepY = 44;
    int viewY = 0;
    bool draggingThumb = false;
    int dragGrabOffset = 0;
    bool inLayout = false;
    Rect<int> lastVisibleArea;
};
} // namespace gc

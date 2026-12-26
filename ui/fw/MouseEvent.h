// Story 46 (Epic 3 P3): the mouse event aggregate (D46-b, blueprint 1.2).
// eventWallMs is the wall-clock millisecond stamp the host passed to Root
// when it dispatched the event (finding F3) - not the OS tick timestamp.
#pragma once

#include "ui/fw/Geometry.h"

#include <cstdint>

namespace gc
{
struct ModifierKeys
{
    bool leftButtonDown = false;
    bool shiftDown = false;

    bool isLeftButtonDown() const noexcept { return leftButtonDown; }
    bool isShiftDown() const noexcept { return shiftDown; }
};

struct MouseWheelDetails
{
    float deltaX = 0.0f;
    float deltaY = 0.0f;
    bool isReversed = false;
};

struct MouseEvent
{
    Point<float> position;        // component-local logical pixels (may be outside bounds during a drag/up)
    std::int64_t eventWallMs = 0; // wall-clock ms stamped at dispatch
    int pointerIndex = 0;
    ModifierKeys mods;
    Point<float> dragStart;       // component-local logical position of the down that began this drag
    Point<int> originInRoot;      // this component's top-left in logical root coordinates

    MouseEvent() = default;

    MouseEvent (Point<float> localPosition, Point<float> dragStartPosition, Point<int> componentOriginInRoot,
                std::int64_t wallMs, int pointer, ModifierKeys modifiers) noexcept
        : position (localPosition),
          eventWallMs (wallMs),
          pointerIndex (pointer),
          mods (modifiers),
          dragStart (dragStartPosition),
          originInRoot (componentOriginInRoot)
    {
    }

    Point<float> getDistanceFromDragStart() const noexcept { return position - dragStart; }

    // Logical coordinates in the root component's coordinate space.
    Point<float> getScreenPosition() const noexcept { return position + originInRoot.toFloat(); }
};
} // namespace gc

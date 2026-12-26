#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include "base/Array.h"
#include "base/Math.h"

namespace gc::ui
{
//==============================================================================
// Two-finger touch bookkeeping for a component whose gestures are driven through
// the ordinary mouseDown/mouseDrag/mouseUp stream (2026-12-25, F166 hands-check).
//
// JUCE's Android peer delivers each finger as its own MouseInputSource
// (MouseEvent::source.getIndex() is the finger) and never synthesises the pinch
// gesture; the Android Activity bridge turns a two-finger scale gesture into
// mouseMagnify (the same message the Windows peer sends). This guard keeps the
// raw pointer stream out of the way: the moment a second finger goes down it
// reports "pinch", the component cancels whatever the first finger had armed,
// and every pointer event is swallowed until all fingers are up - so a pinch
// never pans, drags a handle or commits a tap. A plain single-pointer gesture
// (mouse, pen or one finger) passes through unchanged.
//==============================================================================
class MultiTouchGuard
{
public:
    // Returns true when this press belongs to a pinch (a second finger went
    // down, or a pinch is finishing with one finger left).
    bool pointerDown (int index)
    {
        if (! pointers.contains (index))
            pointers.add (index);
        if (pointers.size() >= 2)
            pinching = true;
        return pinching;
    }

    // Returns true while the pinch is active (two or more fingers down, or the
    // tail after the first lift) - the component ignores the drag.
    bool pointerDrag (int index)
    {
        gc::ignoreUnused (index);
        return pinching;
    }

    // Returns true when the release is part of a pinch and must be swallowed.
    bool pointerUp (int index)
    {
        const bool swallow = pinching || pointers.size() > 1;
        pointers.removeAllInstancesOf (index);
        if (pointers.isEmpty())
            pinching = false;
        return swallow;
    }

    [[nodiscard]] bool active() const noexcept { return pinching; }
    [[nodiscard]] int pointerCount() const noexcept { return pointers.size(); }
    void reset()
    {
        pointers.clearQuick();
        pinching = false;
    }

private:
    gc::Array<int> pointers;
    bool pinching = false;
};
} // namespace gc::ui

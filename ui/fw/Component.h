// Story 46 (Epic 3 P3): the component tree (D46-a, blueprint 1.2).
// Children are referenced, not owned - the panes hold them as members.
// Delivery rules live in Root (D46-c); repaint only marks a dirty rectangle.
#pragma once

#include "base/String.h"
#include "ui/fw/Colour.h"
#include "ui/fw/FwMacros.h"
#include "ui/fw/Geometry.h"
#include "ui/fw/MouseEvent.h"

#include <vector>

namespace gc
{
class Graphics;
class Root;
enum class Key;

class Component
{
public:
    Component() = default;
    explicit Component (const String& componentName);
    virtual ~Component();
    GC_DECLARE_NON_COPYABLE (Component)

    // --- callbacks -------------------------------------------------------
    virtual void paint (Graphics&) {}
    virtual void paintOverChildren (Graphics&) {}
    virtual void resized() {}
    virtual void visibilityChanged() {}
    virtual void focusGained() {}
    virtual void focusLost() {}
    virtual void mouseDown (const MouseEvent&) {}
    virtual void mouseDrag (const MouseEvent&) {}
    virtual void mouseUp (const MouseEvent&) {}
    virtual void mouseDoubleClick (const MouseEvent&) {}
    virtual void mouseMagnify (const MouseEvent&, float /*scaleFactor*/) {}
    virtual void mouseWheelMove (const MouseEvent&, const MouseWheelDetails&) {}
    virtual bool keyPressed (Key) { return false; }
    virtual void textInput (const String&) {}

    // Story 47: parent notification when a child's bounds change (Viewport re-clamps).
    virtual void childBoundsChanged (Component& /*child*/) {}

    // Story 47: text input bridge (the shell's IME reads and replaces a range
    // through the focused component; only TextEditor answers).
    virtual bool textForInput (String& /*outText*/, int& /*outStart*/, int& /*outEnd*/) const { return false; }
    virtual void replaceTextForInput (int /*start*/, int /*end*/, const String& /*text*/) {}
    virtual void setTextInputSelection (int /*start*/, int /*end*/) {}

    // --- geometry --------------------------------------------------------
    void setBounds (Rect<int> newBounds);
    void setBounds (int x, int y, int w, int h);
    void setSize (int w, int h);
    void setPosition (int x, int y);
    void setPosition (Point<int> position);
    Rect<int> getBounds() const noexcept { return boundsRect; }
    Rect<int> getLocalBounds() const noexcept { return Rect<int> (0, 0, boundsRect.w, boundsRect.h); }
    int getX() const noexcept { return boundsRect.x; }
    int getY() const noexcept { return boundsRect.y; }
    int getWidth() const noexcept { return boundsRect.w; }
    int getHeight() const noexcept { return boundsRect.h; }
    int getRight() const noexcept { return boundsRect.x + boundsRect.w; }
    int getBottom() const noexcept { return boundsRect.y + boundsRect.h; }
    bool contains (Point<int> localPoint) const noexcept;
    Point<int> getTopLeftInRoot() const noexcept;

    // --- tree ------------------------------------------------------------
    void addAndMakeVisible (Component& child);
    void addChildComponent (Component& child);
    void removeChildComponent (Component& child);
    Component* getParentComponent() const noexcept { return parentComponent; }
    int getNumChildComponents() const noexcept { return static_cast<int> (childComponents.size()); }
    Component* getChildComponent (int index) const noexcept;
    void toFront (bool takeKeyboardFocus = false);

    // --- state -----------------------------------------------------------
    bool isVisible() const noexcept { return visibleFlag; }
    bool isShowing() const noexcept;
    void setVisible (bool shouldBeVisible);
    void setOpaque (bool shouldBeOpaque) noexcept { opaqueFlag = shouldBeOpaque; }
    bool isOpaque() const noexcept { return opaqueFlag; }
    void setInterceptsMouseClicks (bool allowClicksOnThisComponent,
                                   bool allowClicksOnChildComponents) noexcept;
    bool interceptsClicksOnSelf() const noexcept { return clickSelf; }
    bool interceptsClicksOnChildren() const noexcept { return clickChildren; }
    void setWantsKeyboardFocus (bool wantsFocus) noexcept { wantsFocusFlag = wantsFocus; }
    bool wantsKeyboardFocus() const noexcept { return wantsFocusFlag; }
    void grabKeyboardFocus();
    void giveAwayKeyboardFocus();
    bool hasKeyboardFocus() const noexcept;
    void repaint();
    void repaint (Rect<int> localArea);
    Root* getRoot() const noexcept;
    const String& getName() const noexcept { return componentName; }

private:
    friend class Root;

    void internalSetFocus (bool nowFocused);
    bool containsLocalPoint (Point<float> rootSpacePoint) const noexcept;
    void collectShowing (std::vector<std::pair<Component*, bool>>& out) const;
    void notifyShowingChanged (const std::vector<std::pair<Component*, bool>>& before);

    Component* parentComponent = nullptr;
    std::vector<Component*> childComponents; // z-order, back to front
    Rect<int> boundsRect;
    String componentName;
    Root* owningRoot = nullptr; // set on the top-level component only
    bool visibleFlag = false;
    bool opaqueFlag = false;
    bool wantsFocusFlag = false;
    bool focusedFlag = false;
    bool clickSelf = true;
    bool clickChildren = true;
};
} // namespace gc

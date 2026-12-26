// Story 46 (Epic 3 P3): component tree implementation (D46-a, D46-c).
#include "ui/fw/Component.h"

#include "ui/fw/Root.h"

#include <algorithm>
#include <utility>

namespace gc
{
Component::Component (const String& componentName) : name (componentName)
{
}

Component::~Component()
{
    if (Root* root = getRoot())
    {
        root->componentDestroyed (*this);
    }

    // Detach children that outlive us: they are referenced, not owned.
    const std::vector<Component*> detached = children;
    children.clear();
    for (Component* child : detached)
    {
        if (child != nullptr && child->parent == this)
        {
            child->parent = nullptr;
        }
    }

    if (parent != nullptr)
    {
        parent->removeChildComponent (*this);
    }
}

void Component::setBounds (Rect<int> newBounds)
{
    if (newBounds == bounds)
    {
        return;
    }

    const bool sizeChanged = newBounds.w != bounds.w || newBounds.h != bounds.h;
    const Point<int> oldTopLeft = getTopLeftInRoot();
    repaint();

    bounds = newBounds;

    if (sizeChanged)
    {
        resized();
    }

    repaint();
    if (parent != nullptr)
    {
        parent->childBoundsChanged (*this);
    }
    (void) oldTopLeft;
}

void Component::setBounds (int x, int y, int w, int h)
{
    setBounds (Rect<int> (x, y, w, h));
}

void Component::setSize (int w, int h)
{
    setBounds (Rect<int> (bounds.x, bounds.y, w, h));
}

void Component::setPosition (int x, int y)
{
    setBounds (Rect<int> (x, y, bounds.w, bounds.h));
}

void Component::setPosition (Point<int> position)
{
    setPosition (position.x, position.y);
}

bool Component::contains (Point<int> localPoint) const noexcept
{
    return localPoint.x >= 0 && localPoint.y >= 0 && localPoint.x < bounds.w && localPoint.y < bounds.h;
}

Point<int> Component::getTopLeftInRoot() const noexcept
{
    int x = bounds.x;
    int y = bounds.y;
    for (const Component* p = parent; p != nullptr; p = p->parent)
    {
        x += p->bounds.x;
        y += p->bounds.y;
    }
    return Point<int> (x, y);
}

void Component::addAndMakeVisible (Component& child)
{
    addChildComponent (child);
    child.setVisible (true);
}

void Component::addChildComponent (Component& child)
{
    if (child.parent == this)
    {
        return;
    }
    if (child.parent != nullptr)
    {
        child.parent->removeChildComponent (child);
    }
    child.parent = this;
    children.push_back (&child);
}

void Component::removeChildComponent (Component& child)
{
    const auto it = std::find (children.begin(), children.end(), &child);
    if (it == children.end())
    {
        return;
    }
    children.erase (it);
    if (child.parent == this)
    {
        child.parent = nullptr;
    }
}

Component* Component::getChildComponent (int index) const noexcept
{
    if (index < 0 || index >= static_cast<int> (children.size()))
    {
        return nullptr;
    }
    return children[static_cast<std::size_t> (index)];
}

void Component::toFront (bool takeKeyboardFocus)
{
    if (parent != nullptr)
    {
        const auto it = std::find (parent->children.begin(), parent->children.end(), this);
        if (it != parent->children.end())
        {
            parent->children.erase (it);
            parent->children.push_back (this);
            repaint();
        }
    }
    if (takeKeyboardFocus)
    {
        grabKeyboardFocus();
    }
}

bool Component::isShowing() const noexcept
{
    return visibleFlag && (parent == nullptr || parent->isShowing());
}

void Component::setVisible (bool shouldBeVisible)
{
    if (visibleFlag == shouldBeVisible)
    {
        return;
    }

    if (! shouldBeVisible && hasKeyboardFocus())
    {
        giveAwayKeyboardFocus();
    }

    std::vector<std::pair<Component*, bool>> before;
    collectShowing (before);

    visibleFlag = shouldBeVisible;
    notifyShowingChanged (before);
}

void Component::collectShowing (std::vector<std::pair<Component*, bool>>& out) const
{
    out.emplace_back (const_cast<Component*> (this), isShowing());
    for (const Component* child : children)
    {
        child->collectShowing (out);
    }
}

void Component::notifyShowingChanged (const std::vector<std::pair<Component*, bool>>& before)
{
    for (const auto& entry : before)
    {
        Component* component = entry.first;
        const bool nowShowing = component->isShowing();
        if (nowShowing == entry.second)
        {
            continue;
        }

        if (Root* root = component->getRoot())
        {
            const Point<int> topLeft = component->getTopLeftInRoot();
            root->repaint (Rect<int> (topLeft.x, topLeft.y, component->bounds.w, component->bounds.h));
        }
        component->visibilityChanged();
    }
}

void Component::setInterceptsMouseClicks (bool allowClicksOnThisComponent,
                                          bool allowClicksOnChildComponents) noexcept
{
    clickSelf = allowClicksOnThisComponent;
    clickChildren = allowClicksOnChildComponents;
}

void Component::grabKeyboardFocus()
{
    if (! wantsFocusFlag)
    {
        return;
    }
    if (Root* root = getRoot())
    {
        root->setFocusComponent (this);
    }
}

void Component::giveAwayKeyboardFocus()
{
    if (Root* root = getRoot(); root != nullptr && root->getFocusedComponent() == this)
    {
        root->setFocusComponent (nullptr);
    }
}

bool Component::hasKeyboardFocus() const noexcept
{
    const Root* root = getRoot();
    return root != nullptr && root->getFocusedComponent() == this;
}

void Component::internalSetFocus (bool nowFocused)
{
    if (focusedFlag == nowFocused)
    {
        return;
    }
    focusedFlag = nowFocused;
    if (nowFocused)
    {
        focusGained();
    }
    else
    {
        focusLost();
    }
}

void Component::repaint()
{
    const Point<int> topLeft = getTopLeftInRoot();
    repaint (Rect<int> (0, 0, bounds.w, bounds.h));
    (void) topLeft;
}

void Component::repaint (Rect<int> localArea)
{
    if (localArea.isEmpty())
    {
        return;
    }
    if (Root* root = getRoot())
    {
        const Point<int> topLeft = getTopLeftInRoot();
        root->repaint (Rect<int> (topLeft.x + localArea.x, topLeft.y + localArea.y, localArea.w, localArea.h));
    }
}

Root* Component::getRoot() const noexcept
{
    const Component* top = this;
    while (top->parent != nullptr)
    {
        top = top->parent;
    }
    return top->owner;
}

bool Component::containsLocalPoint (Point<float> rootSpacePoint) const noexcept
{
    const Point<int> topLeft = getTopLeftInRoot();
    const float localX = rootSpacePoint.x - static_cast<float> (topLeft.x);
    const float localY = rootSpacePoint.y - static_cast<float> (topLeft.y);
    return localX >= 0.0f && localY >= 0.0f
        && localX < static_cast<float> (bounds.w) && localY < static_cast<float> (bounds.h);
}
} // namespace gc

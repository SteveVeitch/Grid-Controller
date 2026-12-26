// Story 46 (Epic 3 P3): component tree implementation (D46-a, D46-c).
#include "ui/fw/Component.h"

#include "ui/fw/Root.h"

#include <algorithm>
#include <utility>

namespace gc
{
Component::Component (const String& newName) : componentName (newName)
{
}

Component::~Component()
{
    if (Root* root = getRoot())
    {
        root->componentDestroyed (*this);
    }

    // Detach children that outlive us: they are referenced, not owned.
    const std::vector<Component*> detached = childComponents;
    childComponents.clear();
    for (Component* child : detached)
    {
        if (child != nullptr && child->parentComponent == this)
        {
            child->parentComponent = nullptr;
        }
    }

    if (parentComponent != nullptr)
    {
        parentComponent->removeChildComponent (*this);
    }
}

void Component::setBounds (Rect<int> newBounds)
{
    if (newBounds == boundsRect)
    {
        return;
    }

    const bool sizeChanged = newBounds.w != boundsRect.w || newBounds.h != boundsRect.h;
    const Point<int> oldTopLeft = getTopLeftInRoot();
    repaint();

    boundsRect = newBounds;

    if (sizeChanged)
    {
        resized();
    }

    repaint();
    if (parentComponent != nullptr)
    {
        parentComponent->childBoundsChanged (*this);
    }
    (void) oldTopLeft;
}

void Component::setBounds (int x, int y, int w, int h)
{
    setBounds (Rect<int> (x, y, w, h));
}

void Component::setSize (int w, int h)
{
    setBounds (Rect<int> (boundsRect.x, boundsRect.y, w, h));
}

void Component::setPosition (int x, int y)
{
    setBounds (Rect<int> (x, y, boundsRect.w, boundsRect.h));
}

void Component::setPosition (Point<int> position)
{
    setPosition (position.x, position.y);
}

bool Component::contains (Point<int> localPoint) const noexcept
{
    return localPoint.x >= 0 && localPoint.y >= 0 && localPoint.x < boundsRect.w && localPoint.y < boundsRect.h;
}

Point<int> Component::getTopLeftInRoot() const noexcept
{
    int x = boundsRect.x;
    int y = boundsRect.y;
    for (const Component* p = parentComponent; p != nullptr; p = p->parentComponent)
    {
        x += p->boundsRect.x;
        y += p->boundsRect.y;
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
    if (child.parentComponent == this)
    {
        return;
    }
    if (child.parentComponent != nullptr)
    {
        child.parentComponent->removeChildComponent (child);
    }
    child.parentComponent = this;
    childComponents.push_back (&child);
}

void Component::removeChildComponent (Component& child)
{
    const auto it = std::find (childComponents.begin(), childComponents.end(), &child);
    if (it == childComponents.end())
    {
        return;
    }
    childComponents.erase (it);
    if (child.parentComponent == this)
    {
        child.parentComponent = nullptr;
    }
}

Component* Component::getChildComponent (int index) const noexcept
{
    if (index < 0 || index >= static_cast<int> (childComponents.size()))
    {
        return nullptr;
    }
    return childComponents[static_cast<std::size_t> (index)];
}

void Component::toFront (bool takeKeyboardFocus)
{
    if (parentComponent != nullptr)
    {
        const auto it = std::find (parentComponent->childComponents.begin(), parentComponent->childComponents.end(), this);
        if (it != parentComponent->childComponents.end())
        {
            parentComponent->childComponents.erase (it);
            parentComponent->childComponents.push_back (this);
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
    return visibleFlag && (parentComponent == nullptr || parentComponent->isShowing());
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
    for (const Component* child : childComponents)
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
            root->repaint (Rect<int> (topLeft.x, topLeft.y, component->boundsRect.w, component->boundsRect.h));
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
    repaint (Rect<int> (0, 0, boundsRect.w, boundsRect.h));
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
    while (top->parentComponent != nullptr)
    {
        top = top->parentComponent;
    }
    return top->owningRoot;
}

bool Component::containsLocalPoint (Point<float> rootSpacePoint) const noexcept
{
    const Point<int> topLeft = getTopLeftInRoot();
    const float localX = rootSpacePoint.x - static_cast<float> (topLeft.x);
    const float localY = rootSpacePoint.y - static_cast<float> (topLeft.y);
    return localX >= 0.0f && localY >= 0.0f
        && localX < static_cast<float> (boundsRect.w) && localY < static_cast<float> (boundsRect.h);
}
} // namespace gc

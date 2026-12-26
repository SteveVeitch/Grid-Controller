// Story 46 (Epic 3 P3): Root implementation - component tree delivery,
// dirty-rectangle repaint, focus, timers, posted work and system fonts.
#include "ui/fw/Root.h"

#include "base/Time.h"
#include "ui/fw/Font.h"
#include "ui/fw/Graphics.h"
#include "ui/fw/Timer.h"
#include "ui/fw/Viewport.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

namespace gc
{
namespace
{
inline int roundHalfUp (float value) noexcept
{
    return static_cast<int> (std::floor (value + 0.5f));
}

constexpr std::int64_t kDoubleClickMs = 400;
constexpr float kDoubleClickDistance = 10.0f;
} // namespace

Root::Root (Backend& backendIn, Component& rootComponentIn, Options options)
    : backend (backendIn),
      rootComponent (rootComponentIn),
      logSink (std::move (options.logSink)),
      clock (std::move (options.clock))
{
    if (! clock)
    {
        clock = [] () -> std::int64_t { return Time::getCurrentTime().toMilliseconds(); };
    }
    scale = options.initialScale > 0.01f ? options.initialScale : 1.0f;

    TimerRegistry::instance().setClock (clock);

    // System fonts: the Backend supplies the bytes; Font caches and resolves.
    Font::setSystemFontLoader ([this] (bool monospace, bool bold,
                                       std::vector<std::uint8_t>& bytes,
                                       int& faceIndex, std::string& descriptor)
    {
        return backend.systemFont (monospace, bold, bytes, descriptor, faceIndex);
    });
    Font::loadSystemFonts();

    if (logSink)
    {
        const std::string report = Font::loadReport().toStdString();
        std::size_t start = 0;
        while (start <= report.size())
        {
            const std::size_t end = report.find ('\n', start);
            const std::string line = report.substr (start, end == std::string::npos ? std::string::npos : end - start);
            if (! line.empty())
            {
                logSink (line.c_str());
            }
            if (end == std::string::npos)
            {
                break;
            }
            start = end + 1;
        }
    }

    rootComponent.owningRoot = this;
    rootComponent.parentComponent = nullptr;
    rootComponent.setVisible (true);
    logicalW = rootComponent.getWidth();
    logicalH = rootComponent.getHeight();
}

Root::~Root()
{
    focused = nullptr;
    captures.clear();
    if (rootComponent.owningRoot == this)
    {
        rootComponent.owningRoot = nullptr;
    }
    Font::setSystemFontLoader ({});
}

void Root::recomputeLogicalSize()
{
    if (physW <= 0 || physH <= 0)
    {
        return;
    }

    logicalW = std::max (1, static_cast<int> (std::lround (static_cast<double> (physW) / scale)));
    logicalH = std::max (1, static_cast<int> (std::lround (static_cast<double> (physH) / scale)));
    rootComponent.setBounds (Rect<int> (0, 0, logicalW, logicalH));
}

void Root::onResize (int physicalWidth, int physicalHeight)
{
    const int w = std::max (1, physicalWidth);
    const int h = std::max (1, physicalHeight);

    if (w != physW || h != physH || pixels.size() != static_cast<std::size_t> (w) * static_cast<std::size_t> (h))
    {
        physW = w;
        physH = h;
        pixels.assign (static_cast<std::size_t> (w) * static_cast<std::size_t> (h), 0xFF000000u);
    }

    canvas.setTarget (pixels.data(), physW, physH);
    recomputeLogicalSize();
    markDirtyPhysical (0, 0, physW, physH);
    maybeRequestFrame();
}

void Root::onScaleFactorChanged (float newScale)
{
    if (! (newScale > 0.01f) || std::fabs (newScale - scale) < 0.0001f)
    {
        return;
    }

    scale = newScale;
    if (physW > 0 && physH > 0)
    {
        recomputeLogicalSize();
        markDirtyPhysical (0, 0, physW, physH);
        maybeRequestFrame();
    }
}

void Root::maybeRequestFrame()
{
    if (physW <= 0 || physH <= 0 || frameRequested)
    {
        return;
    }

    frameRequested = true;
    backend.requestFrame();
}

void Root::markDirtyPhysical (int x, int y, int w, int h)
{
    if (physW <= 0 || physH <= 0 || w <= 0 || h <= 0)
    {
        return;
    }

    const int x0 = std::max (0, x);
    const int y0 = std::max (0, y);
    const int x1 = std::min (physW, x + w);
    const int y1 = std::min (physH, y + h);
    if (x1 <= x0 || y1 <= y0)
    {
        return;
    }

    const int nx = x0;
    const int ny = y0;
    const int nw = x1 - x0;
    const int nh = y1 - y0;

    if (! dirty)
    {
        dirty = true;
        dirtyX = nx;
        dirtyY = ny;
        dirtyW = nw;
        dirtyH = nh;
        return;
    }

    const int ux0 = std::min (dirtyX, nx);
    const int uy0 = std::min (dirtyY, ny);
    const int ux1 = std::max (dirtyX + dirtyW, nx + nw);
    const int uy1 = std::max (dirtyY + dirtyH, ny + nh);
    dirtyX = ux0;
    dirtyY = uy0;
    dirtyW = ux1 - ux0;
    dirtyH = uy1 - uy0;
}

void Root::repaint (Rect<int> logicalArea)
{
    if (logicalArea.isEmpty())
    {
        return;
    }

    const int x0 = static_cast<int> (std::floor (static_cast<double> (logicalArea.x) * scale));
    const int y0 = static_cast<int> (std::floor (static_cast<double> (logicalArea.y) * scale));
    const int x1 = static_cast<int> (std::ceil (static_cast<double> (logicalArea.x + logicalArea.w) * scale));
    const int y1 = static_cast<int> (std::ceil (static_cast<double> (logicalArea.y + logicalArea.h) * scale));
    markDirtyPhysical (x0, y0, x1 - x0, y1 - y0);
    maybeRequestFrame();
}

void Root::onFrame()
{
    frameRequested = false;

    if (physW <= 0 || physH <= 0 || ! dirty)
    {
        return;
    }

    const int sx = dirtyX;
    const int sy = dirtyY;
    const int sw = dirtyW;
    const int sh = dirtyH;
    dirty = false;
    dirtyX = 0;
    dirtyY = 0;
    dirtyW = 0;
    dirtyH = 0;

    canvas.setTarget (pixels.data(), physW, physH);
    canvas.fillRect (sx, sy, sw, sh, Colour (0xFF000000u));
    canvas.setBaseClip (Rect<int> (sx, sy, sw, sh));

    Graphics graphics (canvas);
    graphics.setScaleFactor (scale);
    paintInto (graphics, rootComponent, Rect<int> (sx, sy, sw, sh));

    const PixelBuffer buffer { pixels.data(), physW, physH, sx, sy, sw, sh };
    backend.present (buffer);
}

void Root::paintInto (Graphics& graphics, Component& component, Rect<int> clipDevice)
{
    if (clipDevice.isEmpty() || ! component.isVisible())
    {
        return;
    }

    const Point<int> origin = component.getTopLeftInRoot();
    const int ox = roundHalfUp (static_cast<float> (origin.x) * scale);
    const int oy = roundHalfUp (static_cast<float> (origin.y) * scale);
    const int ex = roundHalfUp (static_cast<float> (origin.x + component.getWidth()) * scale);
    const int ey = roundHalfUp (static_cast<float> (origin.y + component.getHeight()) * scale);
    const Rect<int> componentDevice (ox, oy, ex - ox, ey - oy);
    const Rect<int> own = clipDevice.getIntersection (componentDevice);
    if (own.isEmpty())
    {
        return;
    }

    graphics.saveState();
    graphics.setOrigin (ox, oy);
    const bool clipped = graphics.reduceClipRegion (Rect<int> (0, 0, component.getWidth(), component.getHeight()));
    if (clipped)
    {
        if (! ownPaintSuppressed (component, own))
        {
            component.paint (graphics);
        }

        // Children are painted in z-order, back to front.
        for (Component* child : component.childComponents)
        {
            if (child != nullptr)
            {
                paintInto (graphics, *child, own);
            }
        }

        graphics.setOrigin (ox, oy);
        component.paintOverChildren (graphics);
    }
    graphics.restoreState();
}

bool Root::ownPaintSuppressed (const Component& component, Rect<int> ownDeviceClip) const
{
    for (const Component* child : component.childComponents)
    {
        if (child == nullptr || ! child->isVisible() || ! child->isOpaque())
        {
            continue;
        }
        const Point<int> childOrigin = child->getTopLeftInRoot();
        const int x0 = roundHalfUp (static_cast<float> (childOrigin.x) * scale);
        const int y0 = roundHalfUp (static_cast<float> (childOrigin.y) * scale);
        const int x1 = roundHalfUp (static_cast<float> (childOrigin.x + child->getWidth()) * scale);
        const int y1 = roundHalfUp (static_cast<float> (childOrigin.y + child->getHeight()) * scale);
        const Rect<int> childDevice (x0, y0, x1 - x0, y1 - y0);
        if (childDevice.contains (ownDeviceClip))
        {
            return true;
        }
    }
    return false;
}

Component* Root::findTarget (Component& component, Point<float> rootPosition) const
{
    if (! component.isVisible() || ! component.containsLocalPoint (rootPosition))
    {
        return nullptr;
    }

    if (component.interceptsClicksOnChildren())
    {
        for (auto it = component.childComponents.rbegin(); it != component.childComponents.rend(); ++it)
        {
            Component* child = *it;
            if (child == nullptr || ! child->isVisible() || ! child->containsLocalPoint (rootPosition))
            {
                continue;
            }
            if (Component* hit = findTarget (*child, rootPosition))
            {
                return hit;
            }
        }
    }

    return component.interceptsClicksOnSelf() ? &component : nullptr;
}

Root::Capture* Root::findCapture (std::vector<Capture>& list, int pointer) noexcept
{
    for (auto& capture : list)
    {
        if (capture.pointer == pointer)
        {
            return &capture;
        }
    }
    return nullptr;
}

Root::Capture* Root::captureFor (int pointer, bool create)
{
    if (Capture* existing = findCapture (captures, pointer))
    {
        return existing;
    }
    if (! create || captures.size() >= 32)
    {
        return nullptr;
    }
    Capture fresh;
    fresh.pointer = pointer;
    captures.push_back (fresh);
    return &captures.back();
}

MouseEvent Root::makeEvent (Component& target, Point<float> rootPosition, const Capture& capture,
                            bool leftButtonDown, std::int64_t wallMs) const
{
    const Point<int> origin = target.getTopLeftInRoot();
    const Point<float> local = rootPosition - origin.toFloat();
    const Point<float> downLocal = capture.downRoot - origin.toFloat();
    ModifierKeys mods;
    mods.leftButtonDown = leftButtonDown;
    mods.shiftDown = false;
    return MouseEvent (local, downLocal, origin, wallMs, capture.pointer, mods);
}

void Root::onPointerDown (int pointer, float x, float y, std::int64_t wallMs)
{
    Capture* capture = captureFor (pointer, true);
    if (capture == nullptr)
    {
        return;
    }

    const Point<float> rootPosition (x, y);
    Component* target = findTarget (rootComponent, rootPosition);
    if (target == nullptr)
    {
        capture->active = false;
        capture->target = nullptr;
        capture->clicks = 0;
        capture->lastDownTarget = nullptr;
        return;
    }

    // Story 47: a tap moves keyboard focus to the nearest focus-wanting
    // component under the pointer, or clears it (the old toolkit did this, and
    // the panes' onFocusLost handlers rely on it to commit an editor).
    Component* focusTarget = nullptr;
    for (Component* component = target; component != nullptr; component = component->getParentComponent())
    {
        if (component->wantsKeyboardFocus())
        {
            focusTarget = component;
            break;
        }
    }
    setFocusComponent (focusTarget);

    const bool isDouble = capture->lastDownTarget == target
        && wallMs >= capture->lastDownWallMs
        && (wallMs - capture->lastDownWallMs) <= kDoubleClickMs
        && rootPosition.getDistanceFrom (capture->lastDownRoot) <= kDoubleClickDistance;

    capture->clicks = isDouble ? 2 : 1;
    capture->active = true;
    capture->target = target;
    capture->downRoot = rootPosition;
    capture->downWallMs = wallMs;
    capture->lastDownTarget = target;
    capture->lastDownWallMs = wallMs;
    capture->lastDownRoot = rootPosition;

    MouseEvent event = makeEvent (*target, rootPosition, *capture, true, wallMs);
    target->mouseDown (event);
}

void Root::onPointerMove (int pointer, float x, float y, std::int64_t wallMs)
{
    Capture* capture = findCapture (captures, pointer);
    if (capture == nullptr || ! capture->active || capture->target == nullptr)
    {
        return;
    }

    Component* target = capture->target;
    MouseEvent event = makeEvent (*target, Point<float> (x, y), *capture, true, wallMs);
    target->mouseDrag (event);
}

void Root::onPointerUp (int pointer, float x, float y, std::int64_t wallMs)
{
    Capture* capture = findCapture (captures, pointer);
    if (capture == nullptr)
    {
        return;
    }

    if (! capture->active || capture->target == nullptr)
    {
        capture->active = false;
        capture->target = nullptr;
        return;
    }

    Component* target = capture->target;
    const int clicks = capture->clicks;
    MouseEvent event = makeEvent (*target, Point<float> (x, y), *capture, false, wallMs);
    capture->active = false;
    capture->target = nullptr;

    target->mouseUp (event);
    if (clicks >= 2)
    {
        target->mouseDoubleClick (event);
    }
}

void Root::onMagnify (float x, float y, float scaleFactor, std::int64_t wallMs)
{
    const Point<float> rootPosition (x, y);
    Component* target = findTarget (rootComponent, rootPosition);
    if (target == nullptr)
    {
        return;
    }

    Capture temp;
    temp.downRoot = rootPosition;
    MouseEvent event = makeEvent (*target, rootPosition, temp, false, wallMs);
    target->mouseMagnify (event, scaleFactor);
}

void Root::onWheel (float x, float y, float deltaX, float deltaY)
{
    const Point<float> rootPosition (x, y);
    Component* target = findTarget (rootComponent, rootPosition);
    if (target == nullptr)
    {
        return;
    }

    Capture temp;
    temp.downRoot = rootPosition;
    MouseEvent event = makeEvent (*target, rootPosition, temp, false, 0);
    MouseWheelDetails details;
    details.deltaX = deltaX;
    details.deltaY = deltaY;
    details.isReversed = false;

    for (Component* component = target; component != nullptr; component = component->getParentComponent())
    {
        Viewport* viewport = dynamic_cast<Viewport*> (component);
        const int before = viewport != nullptr ? viewport->getViewPositionY() : 0;
        component->mouseWheelMove (event, details);
        if (viewport != nullptr && viewport->getViewPositionY() != before)
        {
            break;
        }
    }
}

void Root::onKey (Key key)
{
    for (Component* component = focused; component != nullptr; component = component->getParentComponent())
    {
        if (component->keyPressed (key))
        {
            return;
        }
    }
}

void Root::onTextInput (const char* utf8)
{
    if (utf8 == nullptr || focused == nullptr)
    {
        return;
    }
    focused->textInput (String (utf8));
}

void Root::setFocusComponent (Component* newFocus)
{
    if (focused == newFocus)
    {
        return;
    }

    Component* old = focused;
    focused = newFocus;
    if (old != nullptr)
    {
        old->internalSetFocus (false);
    }
    if (focused != nullptr)
    {
        focused->internalSetFocus (true);
    }
}

void Root::componentDestroyed (Component& component)
{
    if (focused == &component)
    {
        focused = nullptr;
    }
    for (auto& capture : captures)
    {
        if (capture.target == &component)
        {
            capture.target = nullptr;
            capture.active = false;
        }
        if (capture.lastDownTarget == &component)
        {
            capture.lastDownTarget = nullptr;
        }
    }
}

void Root::setTextInputActive (bool active)
{
    if (active == textInputActive)
    {
        return;
    }
    textInputActive = active;
    if (active)
    {
        backend.startTextInput();
    }
    else
    {
        backend.stopTextInput();
    }
}

bool Root::focusedTextForInput (String& outText, int& outStart, int& outEnd) const
{
    if (focused == nullptr)
    {
        return false;
    }
    return focused->textForInput (outText, outStart, outEnd);
}

void Root::replaceFocusedTextForInput (int start, int end, const String& text)
{
    if (focused != nullptr)
    {
        focused->replaceTextForInput (start, end, text);
    }
}

void Root::setFocusedTextInputSelection (int start, int end)
{
    if (focused != nullptr)
    {
        focused->setTextInputSelection (start, end);
    }
}

int Root::millisecondsUntilNextTimer() const
{
    const std::int64_t next = TimerRegistry::instance().nextDueMs();
    if (next < 0)
    {
        return -1;
    }
    const std::int64_t now = clock();
    if (next <= now)
    {
        return 0;
    }
    return static_cast<int> (std::min<std::int64_t> (next - now, std::numeric_limits<int>::max()));
}

void Root::post (std::function<void()> fn)
{
    if (! fn)
    {
        return;
    }

    {
        std::lock_guard<std::mutex> lock (postedMutex);
        postedWork.push_back (std::move (fn));
    }
    backend.post ([this]
    {
        onPoll();
    });
}

void Root::drainPosted()
{
    std::deque<std::function<void()>> local;
    {
        std::lock_guard<std::mutex> lock (postedMutex);
        local.swap (postedWork);
    }
    for (auto& fn : local)
    {
        if (fn)
        {
            fn();
        }
    }
}

void Root::runTimers()
{
    TimerRegistry::instance().runDue (clock());
}

void Root::onPoll()
{
    if (inPoll)
    {
        return;
    }

    inPoll = true;
    drainPosted();
    runTimers();
    inPoll = false;
}
} // namespace gc

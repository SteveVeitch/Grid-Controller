// Story 46 (Epic 3 P3): Root and Root::Backend (D46-e, blueprint 1.3).
// Root is platform-neutral and shared by both shells. It owns the root
// component, the back buffer, the dirty rectangle, focus and pointer capture,
// and turns normalised host input into Component callbacks.
#pragma once

#include "ui/fw/Canvas.h"
#include "ui/fw/Component.h"
#include "ui/fw/FwMacros.h"
#include "ui/fw/MouseEvent.h"
#include "ui/fw/PixelBuffer.h"

#include <cstdint>
#include <deque>
#include <functional>
#include <mutex>
#include <vector>

namespace gc
{
enum class Key
{
    backspace,
    del,
    left,
    right,
    home,
    end,
    enter,
    escape,
    tab
};

class Graphics;

class Root
{
public:
    struct Backend
    {
        virtual ~Backend() = default;

        virtual void present (const PixelBuffer& buffer) = 0;
        virtual void requestFrame() = 0;
        virtual void post (std::function<void()> fn) = 0;
        virtual void startTextInput() = 0;
        virtual void stopTextInput() = 0;

        // System font bytes (never shipped): descriptor for logs, TTC index.
        virtual bool systemFont (bool monospace, bool bold,
                                 std::vector<std::uint8_t>& bytes,
                                 std::string& descriptor, int& faceIndex) = 0;
    };

    struct Options
    {
        std::function<void (const char*)> logSink;
        std::function<std::int64_t()> clock; // wall-clock ms; defaults to gc::Time
        float initialScale;

        Options() noexcept : initialScale (1.0f) {}
    };

    Root (Backend& backend, Component& rootComponent, Options options = {});
    ~Root();
    GC_DECLARE_NON_COPYABLE (Root)

    // Normalised host entry points (blueprint 1.3). Coordinates are logical;
    // wallMs is the wall-clock millisecond stamp taken when the host delivered
    // the event (finding F3).
    void onPointerDown (int pointer, float x, float y, std::int64_t wallMs);
    void onPointerMove (int pointer, float x, float y, std::int64_t wallMs);
    void onPointerUp (int pointer, float x, float y, std::int64_t wallMs);
    void onMagnify (float x, float y, float scaleFactor, std::int64_t wallMs);
    void onWheel (float x, float y, float deltaX, float deltaY);
    void onResize (int physicalWidth, int physicalHeight);
    void onScaleFactorChanged (float newScale);
    void onTextInput (const char* utf8);
    void onKey (Key key);
    void onFrame();
    void onPoll();
    void post (std::function<void()> fn);
    void setTextInputActive (bool active);

    int logicalWidth() const noexcept { return logicalW; }
    int logicalHeight() const noexcept { return logicalH; }
    float scaleFactor() const noexcept { return scale; }
    bool wantsFrame() const noexcept { return frameRequested; }
    Rect<int> dirtyRect() const noexcept
    {
        return dirty ? Rect<int> (dirtyX, dirtyY, dirtyW, dirtyH) : Rect<int>();
    }
    int millisecondsUntilNextTimer() const;
    Component* getFocusedComponent() const noexcept { return focused; }

    // Story 47: text input bridge for the shell's IME shadow buffer.
    bool focusedTextForInput (String& outText, int& outStart, int& outEnd) const;
    void replaceFocusedTextForInput (int start, int end, const String& text);
    void setFocusedTextInputSelection (int start, int end);

    // Marks a logical (root-space) rectangle dirty and asks for a frame.
    void repaint (Rect<int> logicalArea);

private:
    friend class Component;

    struct Capture
    {
        int pointer = 0;
        bool active = false;
        Component* target = nullptr;
        Point<float> downRoot;
        std::int64_t downWallMs = 0;
        Component* lastDownTarget = nullptr;
        std::int64_t lastDownWallMs = 0;
        Point<float> lastDownRoot;
        int clicks = 0;
    };

    void recomputeLogicalSize();
    void maybeRequestFrame();
    void markDirtyPhysical (int x, int y, int w, int h);
    Component* findTarget (Component& component, Point<float> rootPosition) const;
    Capture* captureFor (int pointer, bool create);
    static Capture* findCapture (std::vector<Capture>& captures, int pointer) noexcept;
    MouseEvent makeEvent (Component& target, Point<float> rootPosition, const Capture& capture,
                          bool leftButtonDown, std::int64_t wallMs) const;
    void paintInto (Graphics& graphics, Component& component, Rect<int> clipDevice);
    bool ownPaintSuppressed (const Component& component, Rect<int> ownDeviceClip) const;
    void setFocusComponent (Component* newFocus);
    void componentDestroyed (Component& component);
    void drainPosted();
    void runTimers();

    Backend& backend;
    Component& rootComponent;
    std::function<void (const char*)> logSink;
    std::function<std::int64_t()> clock;

    Canvas canvas;
    std::vector<std::uint32_t> pixels;
    int physW = 0;
    int physH = 0;
    int logicalW = 0;
    int logicalH = 0;
    float scale = 1.0f;

    bool dirty = false;
    int dirtyX = 0;
    int dirtyY = 0;
    int dirtyW = 0;
    int dirtyH = 0;
    bool frameRequested = false;

    bool inPoll = false;
    bool textInputActive = false;
    std::mutex postedMutex;
    std::deque<std::function<void()>> postedWork;

    std::vector<Capture> captures;
    Component* focused = nullptr;
};
} // namespace gc

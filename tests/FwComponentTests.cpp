// Story 46 (Epic 3 P3): tests for the own component tree, input delivery,
// timers, posted work and the TextEditor / Viewport widgets. The doctest main
// lives in PadGridTests.cpp; this is a case-only TU. All fw types are
// explicitly qualified with gc:: because the test binary also links the old
// toolkit.

#include <doctest/doctest.h>

#include "ui/fw/Component.h"
#include "ui/fw/Root.h"
#include "ui/fw/Timer.h"
#include "ui/fw/TextEditor.h"
#include "ui/fw/Viewport.h"
#include "ui/fw/Graphics.h"
#include "ui/fw/Image.h"
#include "ui/fw/Font.h"
#include "FwTestFonts.h"

#include <atomic>
#include <cmath>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace
{
struct RecordingBackend final : gc::Root::Backend
{
    int presentCount = 0;
    int requestFrameCount = 0;
    int startTextInputCount = 0;
    int stopTextInputCount = 0;
    int fontCalls = 0;
    std::vector<gc::PixelBuffer> presented;
    std::vector<std::function<void()>> posted;
    std::vector<std::uint32_t> lastPixels;

    void present (const gc::PixelBuffer& buffer) override
    {
        ++presentCount;
        presented.push_back (buffer);
        if (buffer.pixels != nullptr && buffer.width > 0 && buffer.height > 0)
        {
            lastPixels.assign (buffer.pixels,
                               buffer.pixels + static_cast<std::size_t> (buffer.width) * static_cast<std::size_t> (buffer.height));
        }
    }

    void requestFrame() override { ++requestFrameCount; }
    void post (std::function<void()> fn) override { posted.push_back (std::move (fn)); }
    void startTextInput() override { ++startTextInputCount; }
    void stopTextInput() override { ++stopTextInputCount; }

    bool systemFont (bool monospace, bool bold, std::vector<std::uint8_t>& bytes,
                     std::string& descriptor, int& faceIndex) override
    {
        ++fontCalls;
        return gc::test::loadWindowsSystemFont (monospace, bold, bytes, faceIndex, descriptor);
    }
};

struct FakeClock
{
    std::int64_t now = 1000;
};

struct Probe final : gc::Component
{
    int paints = 0;
    int overPaints = 0;
    int downs = 0;
    int drags = 0;
    int ups = 0;
    int doubles = 0;
    int wheels = 0;
    int magnifies = 0;
    int resizedCount = 0;
    int visibilityCount = 0;
    int focusGains = 0;
    int focusLosses = 0;
    int keyPressedCalls = 0;
    bool handledKeys = false;
    float lastMagnifyScale = 0.0f;
    bool lastDownLeft = false;
    bool lastUpLeft = true;
    int lastPointer = -1;
    gc::MouseEvent lastEvent;
    gc::MouseWheelDetails lastWheel;
    std::string textReceived;
    std::vector<std::string> log;
    std::function<void (gc::Graphics&)> paintCallback;
    bool captureClip = false;
    gc::Rect<int> lastPaintClip;

    void paint (gc::Graphics& graphics) override
    {
        ++paints;
        log.push_back ("paint");
        if (captureClip)
        {
            lastPaintClip = graphics.getClipBounds();
        }
        if (paintCallback)
        {
            paintCallback (graphics);
        }
    }
    void paintOverChildren (gc::Graphics&) override { ++overPaints; log.push_back ("over"); }
    void resized() override { ++resizedCount; }
    void visibilityChanged() override { ++visibilityCount; }
    void focusGained() override { ++focusGains; log.push_back ("focusGain"); }
    void focusLost() override { ++focusLosses; log.push_back ("focusLoss"); }
    void mouseDown (const gc::MouseEvent& event) override
    {
        ++downs;
        lastEvent = event;
        lastDownLeft = event.mods.isLeftButtonDown();
        lastPointer = event.pointerIndex;
        log.push_back ("down");
    }
    void mouseDrag (const gc::MouseEvent& event) override
    {
        ++drags;
        lastEvent = event;
        lastPointer = event.pointerIndex;
        log.push_back ("drag");
    }
    void mouseUp (const gc::MouseEvent& event) override
    {
        ++ups;
        lastEvent = event;
        lastUpLeft = event.mods.isLeftButtonDown();
        lastPointer = event.pointerIndex;
        log.push_back ("up");
    }
    void mouseDoubleClick (const gc::MouseEvent& event) override
    {
        ++doubles;
        lastEvent = event;
        log.push_back ("double");
    }
    void mouseMagnify (const gc::MouseEvent& event, float scaleFactor) override
    {
        ++magnifies;
        lastEvent = event;
        lastMagnifyScale = scaleFactor;
    }
    void mouseWheelMove (const gc::MouseEvent& event, const gc::MouseWheelDetails& details) override
    {
        ++wheels;
        lastEvent = event;
        lastWheel = details;
    }
    bool keyPressed (gc::Key) override
    {
        ++keyPressedCalls;
        return handledKeys;
    }
    void textInput (const gc::String& text) override { textReceived += text.toStdString(); }
};

struct ProbeTimer final : gc::Timer
{
    int calls = 0;
    std::function<void()> onTick;
    void timerCallback() override
    {
        ++calls;
        if (onTick)
        {
            onTick();
        }
    }
};

struct RootFixture
{
    RecordingBackend backend;
    FakeClock fake;
    Probe rootComponent;
    std::vector<std::string> logs;
    std::unique_ptr<gc::Root> root;

    explicit RootFixture (int width = 200, int height = 200)
    {
        gc::Root::Options options;
        options.logSink = [this] (const char* line) { logs.emplace_back (line != nullptr ? line : ""); };
        options.clock = [this] { return fake.now; };
        root = std::make_unique<gc::Root> (backend, rootComponent, options);
        root->onResize (width, height);
    }

    ~RootFixture() { root.reset(); }

    void flushFrame()
    {
        root->onFrame();
        backend.presentCount = 0;
        backend.requestFrameCount = 0;
        backend.presented.clear();
        rootComponent.paints = 0;
    }

    std::uint32_t pixelAt (int x, int y) const
    {
        if (backend.lastPixels.empty())
        {
            return 0;
        }
        return backend.lastPixels[static_cast<std::size_t> (y) * static_cast<std::size_t> (200) + static_cast<std::size_t> (x)];
    }
};

void addRootChild (RootFixture& fixture, Probe& child, int x, int y, int w, int h)
{
    fixture.rootComponent.addAndMakeVisible (child);
    child.setBounds (x, y, w, h);
}

std::string currentText (const gc::TextEditor& editor)
{
    return editor.getText().toStdString();
}

bool hasPixelChannelAbove (const gc::Image& image, int x0, int y0, int x1, int y1, int minRed, int minGreen, int minBlue)
{
    for (int y = y0; y < y1; ++y)
    {
        for (int x = x0; x < x1; ++x)
        {
            const gc::Colour c = image.getPixelAt (x, y);
            if (c.getRed() >= minRed && c.getGreen() >= minGreen && c.getBlue() >= minBlue)
            {
                return true;
            }
        }
    }
    return false;
}
} // namespace

TEST_SUITE ("story 46 fw component")
{
// --- tree and geometry ----------------------------------------------------

TEST_CASE ("component: addAndMakeVisible adds in order and makes visible; addChildComponent stays hidden")
{
    Probe parent;
    Probe a;
    Probe b;
    parent.addAndMakeVisible (a);
    parent.addAndMakeVisible (b);
    CHECK (a.getParentComponent() == &parent);
    CHECK (b.getParentComponent() == &parent);
    CHECK (a.isVisible());
    CHECK (b.isVisible());
    CHECK (parent.getNumChildComponents() == 2);
    CHECK (parent.getChildComponent (0) == &a);
    CHECK (parent.getChildComponent (1) == &b);
    CHECK (parent.getChildComponent (2) == nullptr);
    CHECK (parent.getChildComponent (-1) == nullptr);

    Probe c;
    parent.addChildComponent (c);
    CHECK (c.getParentComponent() == &parent);
    CHECK_FALSE (c.isVisible());
    CHECK (parent.getNumChildComponents() == 3);
}

TEST_CASE ("component: setBounds and setSize call resized once per size change; bounds accessors")
{
    Probe p;
    p.setBounds (10, 20, 30, 40);
    CHECK (p.resizedCount == 1);
    CHECK (p.getX() == 10);
    CHECK (p.getY() == 20);
    CHECK (p.getWidth() == 30);
    CHECK (p.getHeight() == 40);
    CHECK (p.getRight() == 40);
    CHECK (p.getBottom() == 60);
    CHECK (p.getBounds() == gc::Rect<int> (10, 20, 30, 40));
    CHECK (p.getLocalBounds() == gc::Rect<int> (0, 0, 30, 40));

    p.setPosition (15, 25);
    CHECK (p.resizedCount == 1);
    CHECK (p.getBounds() == gc::Rect<int> (15, 25, 30, 40));

    p.setSize (50, 40);
    CHECK (p.resizedCount == 2);
    p.setBounds (15, 25, 50, 40);
    CHECK (p.resizedCount == 2);

    p.setSize (50, 60);
    CHECK (p.resizedCount == 3);

    CHECK (p.contains ({ 0, 0 }));
    CHECK (p.contains ({ 49, 59 }));
    CHECK_FALSE (p.contains ({ 50, 10 }));
    CHECK_FALSE (p.contains ({ -1, 10 }));
    CHECK_FALSE (p.contains ({ 10, 60 }));
}

TEST_CASE ("component: getTopLeftInRoot sums nested bounds")
{
    Probe outer;
    Probe inner;
    Probe leaf;
    outer.setBounds (10, 20, 100, 100);
    inner.setBounds (5, 7, 50, 50);
    leaf.setBounds (3, 4, 10, 10);
    outer.addAndMakeVisible (inner);
    inner.addAndMakeVisible (leaf);
    CHECK (outer.getTopLeftInRoot() == gc::Point<int> (10, 20));
    CHECK (inner.getTopLeftInRoot() == gc::Point<int> (15, 27));
    CHECK (leaf.getTopLeftInRoot() == gc::Point<int> (18, 31));
}

TEST_CASE ("component: destructor detaches children and clears their parent")
{
    Probe* child = new Probe();
    {
        Probe parent;
        parent.addAndMakeVisible (*child);
        CHECK (child->getParentComponent() == &parent);
    }
    CHECK (child->getParentComponent() == nullptr);
    delete child;
}

// --- visibility and opacity -----------------------------------------------

TEST_CASE ("component: setVisible fires visibilityChanged on self and showing descendants once")
{
    Probe parent;
    Probe child;
    Probe hiddenGrandchild;
    parent.setBounds (0, 0, 100, 100);
    child.setBounds (0, 0, 50, 50);
    hiddenGrandchild.setBounds (0, 0, 10, 10);
    parent.addAndMakeVisible (child);
    child.addAndMakeVisible (hiddenGrandchild);
    hiddenGrandchild.setVisible (false);

    // A component is hidden until setVisible(true) or addAndMakeVisible.
    CHECK_FALSE (parent.isShowing());
    CHECK_FALSE (child.isShowing());
    CHECK_FALSE (hiddenGrandchild.isShowing());

    parent.setVisible (true);
    CHECK (parent.visibilityCount == 1);
    CHECK (child.visibilityCount == 1);
    CHECK (hiddenGrandchild.visibilityCount == 0);
    CHECK (parent.isShowing());
    CHECK (child.isShowing());
    CHECK_FALSE (hiddenGrandchild.isShowing());

    parent.setVisible (false);
    CHECK (parent.visibilityCount == 2);
    CHECK (child.visibilityCount == 2);
    CHECK (hiddenGrandchild.visibilityCount == 0);
    CHECK_FALSE (parent.isShowing());
    CHECK_FALSE (child.isShowing());

    parent.setVisible (false);
    CHECK (parent.visibilityCount == 2);
    CHECK (child.visibilityCount == 2);

    parent.setVisible (true);
    CHECK (parent.visibilityCount == 3);
    CHECK (child.visibilityCount == 3);
    CHECK (hiddenGrandchild.visibilityCount == 0);

    hiddenGrandchild.setVisible (true);
    CHECK (hiddenGrandchild.visibilityCount == 1);
    CHECK (hiddenGrandchild.isShowing());
}

TEST_CASE ("component: hiding a focused component gives away focus with focusLost")
{
    RootFixture fixture;
    Probe p;
    p.setWantsKeyboardFocus (true);
    addRootChild (fixture, p, 10, 10, 50, 50);
    p.grabKeyboardFocus();
    CHECK (p.hasKeyboardFocus());
    CHECK (p.focusGains == 1);

    p.setVisible (false);
    CHECK_FALSE (p.hasKeyboardFocus());
    CHECK (p.focusLosses == 1);
    CHECK (fixture.root->getFocusedComponent() == nullptr);
}

TEST_CASE ("component: setOpaque hint and the opaque-child clip reduction")
{
    RootFixture fixture;

    Probe parent;
    addRootChild (fixture, parent, 10, 10, 50, 50);
    parent.captureClip = true;

    Probe child;
    parent.addAndMakeVisible (child);
    child.setBounds (0, 0, 20, 20);
    CHECK_FALSE (child.isOpaque());
    child.setOpaque (true);
    CHECK (child.isOpaque());

    // Partial opaque child: the parent paints normally with its own clip.
    fixture.flushFrame();
    parent.paints = 0;
    child.paints = 0;
    fixture.root->repaint ({ 0, 0, 200, 200 });
    fixture.root->onFrame();
    CHECK (parent.paints == 1);
    CHECK (child.paints == 1);
    CHECK (parent.lastPaintClip == gc::Rect<int> (0, 0, 50, 50));

    // Full-cover opaque child: the parent's background paint is suppressed.
    child.setBounds (0, 0, 50, 50);
    fixture.flushFrame();
    parent.paints = 0;
    child.paints = 0;
    fixture.root->repaint ({ 0, 0, 200, 200 });
    fixture.root->onFrame();
    CHECK (parent.paints == 0);
    CHECK (child.paints == 1);

    // A hidden opaque child does not suppress the parent.
    child.setVisible (false);
    fixture.flushFrame();
    parent.paints = 0;
    child.paints = 0;
    fixture.root->repaint ({ 0, 0, 200, 200 });
    fixture.root->onFrame();
    CHECK (parent.paints == 1);
    CHECK (child.paints == 0);
}

// --- hit testing ----------------------------------------------------------

TEST_CASE ("hit test: deepest visible child under the point receives mouseDown")
{
    RootFixture fixture;
    Probe parent;
    addRootChild (fixture, parent, 10, 10, 50, 50);
    Probe child;
    parent.addAndMakeVisible (child);
    child.setBounds (5, 5, 20, 20);

    fixture.root->onPointerDown (0, 20.0f, 20.0f, 1000);
    CHECK (child.downs == 1);
    CHECK (parent.downs == 0);
    fixture.root->onPointerUp (0, 20.0f, 20.0f, 1010);

    fixture.root->onPointerDown (0, 12.0f, 12.0f, 1100);
    CHECK (parent.downs == 1);
    CHECK (child.downs == 1);
    fixture.root->onPointerUp (0, 12.0f, 12.0f, 1110);

    CHECK (fixture.rootComponent.downs == 0);
}

TEST_CASE ("hit test: hidden child is skipped and the back sibling wins")
{
    RootFixture fixture;
    Probe front;
    Probe back;
    addRootChild (fixture, back, 10, 10, 50, 50);
    addRootChild (fixture, front, 10, 10, 50, 50);

    fixture.root->onPointerDown (0, 20.0f, 20.0f, 1000);
    fixture.root->onPointerUp (0, 20.0f, 20.0f, 1010);
    CHECK (front.downs == 1);
    CHECK (back.downs == 0);

    front.setVisible (false);
    fixture.root->onPointerDown (0, 20.0f, 20.0f, 1200);
    fixture.root->onPointerUp (0, 20.0f, 20.0f, 1210);
    CHECK (front.downs == 1);
    CHECK (back.downs == 1);
}

TEST_CASE ("hit test: toFront changes which sibling wins")
{
    RootFixture fixture;
    Probe a;
    Probe b;
    addRootChild (fixture, a, 10, 10, 50, 50);
    addRootChild (fixture, b, 10, 10, 50, 50);

    fixture.root->onPointerDown (0, 20.0f, 20.0f, 1000);
    fixture.root->onPointerUp (0, 20.0f, 20.0f, 1010);
    CHECK (b.downs == 1);
    CHECK (a.downs == 0);

    a.toFront();
    fixture.root->onPointerDown (0, 20.0f, 20.0f, 1200);
    fixture.root->onPointerUp (0, 20.0f, 20.0f, 1210);
    CHECK (a.downs == 1);
    CHECK (b.downs == 1);
}

TEST_CASE ("hit test: interceptsMouseClicks (false, true) skips self but not children")
{
    RootFixture fixture;
    Probe underneath;
    addRootChild (fixture, underneath, 0, 0, 200, 200);

    Probe panel;
    addRootChild (fixture, panel, 10, 10, 80, 80);
    panel.setInterceptsMouseClicks (false, true);
    Probe child;
    panel.addAndMakeVisible (child);
    child.setBounds (15, 15, 20, 20);

    fixture.root->onPointerDown (0, 60.0f, 60.0f, 1000);
    fixture.root->onPointerUp (0, 60.0f, 60.0f, 1010);
    CHECK (panel.downs == 0);
    CHECK (underneath.downs == 1);

    fixture.root->onPointerDown (0, 30.0f, 30.0f, 1200);
    fixture.root->onPointerUp (0, 30.0f, 30.0f, 1210);
    CHECK (child.downs == 1);
    CHECK (panel.downs == 0);
}

TEST_CASE ("hit test: interceptsMouseClicks (false, false) falls through to the sibling underneath")
{
    RootFixture fixture;
    Probe underneath;
    addRootChild (fixture, underneath, 0, 0, 200, 200);

    Probe panel;
    addRootChild (fixture, panel, 10, 10, 80, 80);
    panel.setInterceptsMouseClicks (false, false);
    Probe child;
    panel.addAndMakeVisible (child);
    child.setBounds (15, 15, 20, 20);

    fixture.root->onPointerDown (0, 30.0f, 30.0f, 1000);
    fixture.root->onPointerUp (0, 30.0f, 30.0f, 1010);
    CHECK (child.downs == 0);
    CHECK (panel.downs == 0);
    CHECK (underneath.downs == 1);
}

// --- capture (D46-c, AC2) --------------------------------------------------

TEST_CASE ("capture: drag outside bounds still reaches the component with out-of-bounds local coordinates")
{
    RootFixture fixture;
    Probe p;
    addRootChild (fixture, p, 10, 10, 20, 20);

    fixture.root->onPointerDown (0, 15.0f, 15.0f, 1000);
    CHECK (p.downs == 1);
    CHECK (p.lastEvent.position == gc::Point<float> (5.0f, 5.0f));

    fixture.root->onPointerMove (0, 100.0f, 100.0f, 1020);
    CHECK (p.drags == 1);
    CHECK (p.lastEvent.position == gc::Point<float> (90.0f, 90.0f));
    CHECK_FALSE (p.contains ({ 90, 90 }));
}

TEST_CASE ("capture: pointer-up outside bounds reaches the component that received the down (AC2)")
{
    RootFixture fixture;
    Probe p;
    addRootChild (fixture, p, 10, 10, 20, 20);

    fixture.root->onPointerDown (0, 15.0f, 15.0f, 1000);
    fixture.root->onPointerMove (0, 40.0f, 40.0f, 1010);
    fixture.root->onPointerUp (0, 150.0f, 150.0f, 1020);
    CHECK (p.ups == 1);
    CHECK (p.lastEvent.position == gc::Point<float> (140.0f, 140.0f));
    CHECK_FALSE (p.lastUpLeft);
    CHECK (fixture.rootComponent.ups == 0);
}

TEST_CASE ("capture: after up the pointer is released and later moves deliver nothing")
{
    RootFixture fixture;
    Probe p;
    addRootChild (fixture, p, 10, 10, 20, 20);

    fixture.root->onPointerDown (0, 15.0f, 15.0f, 1000);
    fixture.root->onPointerUp (0, 15.0f, 15.0f, 1010);
    CHECK (p.downs == 1);
    CHECK (p.ups == 1);

    fixture.root->onPointerMove (0, 15.0f, 15.0f, 1020);
    fixture.root->onPointerUp (0, 15.0f, 15.0f, 1030);
    CHECK (p.drags == 0);
    CHECK (p.ups == 1);
}

TEST_CASE ("capture: an uncaptured move or up delivers nothing")
{
    RootFixture fixture;
    Probe p;
    addRootChild (fixture, p, 10, 10, 50, 50);

    fixture.root->onPointerMove (7, 20.0f, 20.0f, 1000);
    fixture.root->onPointerUp (7, 20.0f, 20.0f, 1010);
    CHECK (p.downs == 0);
    CHECK (p.drags == 0);
    CHECK (p.ups == 0);
}

TEST_CASE ("capture: a second down on the same pointer re-captures to the new target")
{
    RootFixture fixture;
    Probe a;
    Probe b;
    addRootChild (fixture, a, 10, 10, 20, 20);
    addRootChild (fixture, b, 60, 10, 20, 20);

    fixture.root->onPointerDown (0, 15.0f, 15.0f, 1000);
    CHECK (a.downs == 1);
    fixture.root->onPointerDown (0, 65.0f, 15.0f, 1005);
    CHECK (b.downs == 1);
    fixture.root->onPointerMove (0, 66.0f, 16.0f, 1010);
    fixture.root->onPointerUp (0, 66.0f, 16.0f, 1020);
    CHECK (a.drags == 0);
    CHECK (a.ups == 0);
    CHECK (b.drags == 1);
    CHECK (b.ups == 1);
}

// --- per-pointer streams --------------------------------------------------

TEST_CASE ("streams: two pointers on two components get their own down/drag/up in order")
{
    RootFixture fixture;
    Probe a;
    Probe b;
    addRootChild (fixture, a, 10, 10, 20, 20);
    addRootChild (fixture, b, 60, 10, 20, 20);

    fixture.root->onPointerDown (1, 15.0f, 15.0f, 1000);
    fixture.root->onPointerDown (2, 65.0f, 15.0f, 1001);
    fixture.root->onPointerMove (1, 16.0f, 15.0f, 1002);
    fixture.root->onPointerMove (2, 66.0f, 15.0f, 1003);
    fixture.root->onPointerUp (1, 16.0f, 15.0f, 1004);
    fixture.root->onPointerUp (2, 66.0f, 15.0f, 1005);

    CHECK (a.log == std::vector<std::string> { "down", "drag", "up" });
    CHECK (b.log == std::vector<std::string> { "down", "drag", "up" });
    CHECK (a.lastPointer == 1);
    CHECK (b.lastPointer == 2);
    CHECK (a.lastEvent.eventWallMs == 1004);
    CHECK (b.lastEvent.eventWallMs == 1005);
}

TEST_CASE ("streams: interleaved drags are delivered per pointer in call order")
{
    RootFixture fixture;
    Probe a;
    Probe b;
    addRootChild (fixture, a, 10, 10, 20, 20);
    addRootChild (fixture, b, 60, 10, 20, 20);

    fixture.root->onPointerDown (3, 15.0f, 15.0f, 1000);
    fixture.root->onPointerDown (4, 65.0f, 15.0f, 1001);
    fixture.root->onPointerMove (3, 16.0f, 15.0f, 1002);
    fixture.root->onPointerMove (4, 66.0f, 15.0f, 1003);
    fixture.root->onPointerMove (3, 17.0f, 15.0f, 1004);

    CHECK (a.drags == 2);
    CHECK (b.drags == 1);
    CHECK (a.lastEvent.position == gc::Point<float> (7.0f, 5.0f));
    CHECK (b.lastEvent.position == gc::Point<float> (6.0f, 5.0f));
    fixture.root->onPointerUp (3, 17.0f, 15.0f, 1005);
    fixture.root->onPointerUp (4, 66.0f, 15.0f, 1006);
    CHECK (a.ups == 1);
    CHECK (b.ups == 1);
}

TEST_CASE ("streams: 32 pointers are tracked and a 33rd is ignored")
{
    RootFixture fixture;
    Probe p;
    addRootChild (fixture, p, 0, 0, 200, 200);

    for (int pointer = 0; pointer < 32; ++pointer)
    {
        fixture.root->onPointerDown (pointer, 50.0f, 50.0f, 1000 + pointer);
    }
    CHECK (p.downs == 32);
    fixture.root->onPointerDown (32, 50.0f, 50.0f, 2000);
    CHECK (p.downs == 32);

    for (int pointer = 0; pointer < 32; ++pointer)
    {
        fixture.root->onPointerUp (pointer, 50.0f, 50.0f, 3000 + pointer);
    }
    CHECK (p.ups == 32);
}

// --- MouseEvent fields ----------------------------------------------------

TEST_CASE ("mouse event: position, eventWallMs, pointerIndex, mods and drag distance")
{
    RootFixture fixture;
    Probe p;
    addRootChild (fixture, p, 10, 10, 50, 50);

    fixture.root->onPointerDown (3, 16.0f, 17.0f, 12345);
    CHECK (p.lastEvent.position == gc::Point<float> (6.0f, 7.0f));
    CHECK (p.lastEvent.eventWallMs == 12345);
    CHECK (p.lastEvent.pointerIndex == 3);
    CHECK (p.lastEvent.mods.isLeftButtonDown());
    CHECK_FALSE (p.lastEvent.mods.isShiftDown());
    CHECK (p.lastDownLeft);

    fixture.root->onPointerMove (3, 14.0f, 17.0f, 12350);
    CHECK (p.lastEvent.position == gc::Point<float> (4.0f, 7.0f));
    CHECK (p.lastEvent.mods.isLeftButtonDown());
    CHECK (p.lastEvent.getDistanceFromDragStart() == gc::Point<float> (-2.0f, 0.0f));

    fixture.root->onPointerUp (3, 14.0f, 17.0f, 12360);
    CHECK_FALSE (p.lastUpLeft);
    CHECK_FALSE (p.lastEvent.mods.isLeftButtonDown());
}

TEST_CASE ("mouse event: getScreenPosition includes nested component origins")
{
    RootFixture fixture;
    Probe parent;
    addRootChild (fixture, parent, 10, 10, 100, 100);
    Probe child;
    parent.addAndMakeVisible (child);
    child.setBounds (5, 5, 30, 30);

    fixture.root->onPointerDown (0, 20.0f, 21.0f, 1000);
    CHECK (child.lastEvent.position == gc::Point<float> (5.0f, 6.0f));
    CHECK (child.lastEvent.getScreenPosition() == gc::Point<float> (20.0f, 21.0f));
    fixture.root->onPointerUp (0, 20.0f, 21.0f, 1010);
}

// --- double click ---------------------------------------------------------

TEST_CASE ("double click: second down within 400 ms and 10 px fires mouseDoubleClick after mouseUp")
{
    RootFixture fixture;
    Probe p;
    addRootChild (fixture, p, 10, 10, 50, 50);

    fixture.root->onPointerDown (0, 20.0f, 20.0f, 1000);
    fixture.root->onPointerUp (0, 20.0f, 20.0f, 1010);
    fixture.root->onPointerDown (0, 22.0f, 22.0f, 1200);
    fixture.root->onPointerUp (0, 22.0f, 22.0f, 1210);

    CHECK (p.downs == 2);
    CHECK (p.ups == 2);
    CHECK (p.doubles == 1);
    CHECK (p.log == std::vector<std::string> { "down", "up", "down", "up", "double" });
}

TEST_CASE ("double click: slow or distant second down does not fire mouseDoubleClick")
{
    RootFixture fixture;
    Probe p;
    addRootChild (fixture, p, 10, 10, 80, 80);

    fixture.root->onPointerDown (0, 20.0f, 20.0f, 1000);
    fixture.root->onPointerUp (0, 20.0f, 20.0f, 1010);
    fixture.root->onPointerDown (0, 20.0f, 20.0f, 1500);
    fixture.root->onPointerUp (0, 20.0f, 20.0f, 1510);
    CHECK (p.doubles == 0);

    fixture.root->onPointerDown (0, 60.0f, 60.0f, 1600);
    fixture.root->onPointerUp (0, 60.0f, 60.0f, 1610);
    CHECK (p.doubles == 0);
}

// --- dirty rectangle and paint --------------------------------------------

TEST_CASE ("repaint marks only: no paint or present until onFrame")
{
    RootFixture fixture;
    Probe p;
    addRootChild (fixture, p, 10, 10, 20, 20);
    fixture.flushFrame();
    p.paints = 0;
    CHECK (fixture.rootComponent.paints == 0);

    p.repaint();
    CHECK (p.paints == 0);
    CHECK (fixture.rootComponent.paints == 0);
    CHECK (fixture.backend.presentCount == 0);
    CHECK (fixture.backend.requestFrameCount == 1);
    CHECK (fixture.root->wantsFrame());

    fixture.root->onFrame();
    CHECK (p.paints == 1);
    CHECK (fixture.backend.presentCount == 1);
    CHECK_FALSE (fixture.root->wantsFrame());
}

TEST_CASE ("repaint unions rectangles and one onFrame presents once with the unioned dirty rect")
{
    RootFixture fixture;
    Probe a;
    Probe b;
    addRootChild (fixture, a, 10, 10, 20, 20);
    addRootChild (fixture, b, 50, 30, 10, 10);
    fixture.flushFrame();

    a.repaint();
    b.repaint();
    CHECK (fixture.root->dirtyRect() == gc::Rect<int> (10, 10, 50, 30));
    CHECK (fixture.backend.requestFrameCount == 1);

    fixture.root->onFrame();
    CHECK (fixture.backend.presentCount == 1);
    REQUIRE (fixture.backend.presented.size() == 1);
    const gc::PixelBuffer& buffer = fixture.backend.presented.back();
    CHECK (buffer.dirtyX == 10);
    CHECK (buffer.dirtyY == 10);
    CHECK (buffer.dirtyW == 50);
    CHECK (buffer.dirtyH == 30);
}

TEST_CASE ("onFrame with nothing dirty neither paints nor presents nor requests a frame")
{
    RootFixture fixture;
    fixture.flushFrame();
    fixture.root->onFrame();
    CHECK (fixture.backend.presentCount == 0);
    CHECK (fixture.backend.requestFrameCount == 0);
    CHECK (fixture.rootComponent.paints == 0);
}

TEST_CASE ("requestFrame is called once per frame until the frame runs")
{
    RootFixture fixture;
    Probe p;
    addRootChild (fixture, p, 10, 10, 20, 20);
    fixture.flushFrame();

    p.repaint();
    p.repaint();
    CHECK (fixture.backend.requestFrameCount == 1);
    fixture.root->onFrame();
    CHECK (fixture.backend.requestFrameCount == 1);

    p.repaint();
    CHECK (fixture.backend.requestFrameCount == 2);
    fixture.root->onFrame();
}

TEST_CASE ("child repaint(Rect) dirties only its area and paints only intersecting components")
{
    RootFixture fixture;
    Probe a;
    Probe b;
    addRootChild (fixture, a, 10, 10, 20, 20);
    addRootChild (fixture, b, 100, 100, 20, 20);
    fixture.flushFrame();
    a.paints = 0;
    b.paints = 0;

    a.repaint (gc::Rect<int> (0, 0, 5, 5));
    CHECK (fixture.root->dirtyRect() == gc::Rect<int> (10, 10, 5, 5));
    fixture.root->onFrame();
    CHECK (a.paints == 1);
    CHECK (b.paints == 0);
    CHECK (fixture.rootComponent.paints == 1);
}

TEST_CASE ("paint order: parent paint, children in z-order, then paintOverChildren with component origins")
{
    RootFixture fixture;
    Probe parent;
    addRootChild (fixture, parent, 10, 20, 100, 100);
    parent.paintCallback = [&parent] (gc::Graphics& graphics)
    {
        graphics.setColour (gc::Colour (0xFFFF0000u));
        graphics.fillRect (gc::Rect<int> (0, 0, 1, 1));
    };

    Probe childA;
    Probe childB;
    parent.addAndMakeVisible (childA);
    parent.addAndMakeVisible (childB);
    childA.setBounds (5, 5, 20, 20);
    childB.setBounds (10, 10, 20, 20);
    childA.paintCallback = [&childA] (gc::Graphics& graphics)
    {
        graphics.setColour (gc::Colour (0xFF00FF00u));
        graphics.fillRect (gc::Rect<int> (0, 0, 1, 1));
    };
    childB.paintCallback = [&childB] (gc::Graphics& graphics)
    {
        graphics.setColour (gc::Colour (0xFF0000FFu));
        graphics.fillRect (gc::Rect<int> (0, 0, 1, 1));
    };

    fixture.flushFrame();
    parent.paints = 0;
    parent.overPaints = 0;
    parent.log.clear();
    childA.paints = 0;
    childA.overPaints = 0;
    childA.log.clear();
    childB.paints = 0;
    childB.overPaints = 0;
    childB.log.clear();
    fixture.root->repaint ({ 0, 0, 200, 200 });
    fixture.root->onFrame();

    CHECK (parent.log == std::vector<std::string> { "paint", "over" });
    CHECK (childA.log == std::vector<std::string> { "paint", "over" });
    CHECK (childB.log == std::vector<std::string> { "paint", "over" });
    // Root paints first, then parent, then childA, then childB (z-order).
    // Origin translation: parent (10,20), childA (15,25), childB (20,30).
    CHECK (fixture.pixelAt (10, 20) == 0xFFFF0000u);
    CHECK (fixture.pixelAt (15, 25) == 0xFF00FF00u);
    CHECK (fixture.pixelAt (20, 30) == 0xFF0000FFu);
}

TEST_CASE ("paint: hidden child is not painted and nothing paints outside the root bounds")
{
    RootFixture fixture;
    Probe p;
    addRootChild (fixture, p, 10, 10, 20, 20);
    p.setVisible (false);
    fixture.flushFrame();
    fixture.root->repaint ({ 0, 0, 200, 200 });
    fixture.root->onFrame();
    CHECK (p.paints == 0);
    CHECK (fixture.rootComponent.paints == 1);

    Probe outside;
    addRootChild (fixture, outside, 300, 300, 20, 20);
    fixture.flushFrame();
    outside.paints = 0;
    fixture.root->repaint ({ 0, 0, 200, 200 });
    fixture.root->onFrame();
    CHECK (outside.paints == 0);
}

// --- timers ---------------------------------------------------------------

TEST_CASE ("timer: startTimer/stopTimer/isTimerRunning and startTimerHz converts to ms")
{
    RootFixture fixture;
    ProbeTimer timer;
    CHECK_FALSE (timer.isTimerRunning());
    CHECK (fixture.root->millisecondsUntilNextTimer() == -1);

    timer.startTimer (250);
    CHECK (timer.isTimerRunning());
    CHECK (timer.getTimerInterval() == 250);
    CHECK (fixture.root->millisecondsUntilNextTimer() == 250);

    timer.startTimerHz (10);
    CHECK (timer.getTimerInterval() == 100);
    CHECK (fixture.root->millisecondsUntilNextTimer() == 100);

    timer.stopTimer();
    CHECK_FALSE (timer.isTimerRunning());
    CHECK (fixture.root->millisecondsUntilNextTimer() == -1);

    timer.startTimer (0);
    CHECK_FALSE (timer.isTimerRunning());
}

TEST_CASE ("timer: earliest due fires first and same-deadline timers fire in start order")
{
    RootFixture fixture;
    ProbeTimer first;
    ProbeTimer second;
    std::vector<int> order;
    first.onTick = [&] { order.push_back (1); };
    second.onTick = [&] { order.push_back (2); };

    first.startTimer (200);
    second.startTimer (100);
    fixture.fake.now = 2000;
    fixture.root->onPoll();
    CHECK (order == std::vector<int> { 2, 1 });
    first.stopTimer();
    second.stopTimer();

    ProbeTimer a;
    ProbeTimer b;
    std::vector<std::string> ties;
    a.onTick = [&] { ties.push_back ("a"); };
    b.onTick = [&] { ties.push_back ("b"); };
    const std::int64_t start = fixture.fake.now;
    a.startTimer (100);
    b.startTimer (100);
    (void) start;
    fixture.fake.now += 100;
    fixture.root->onPoll();
    CHECK (ties == std::vector<std::string> { "a", "b" });
    a.stopTimer();
    b.stopTimer();
}

TEST_CASE ("timer: stop inside the callback means no second call")
{
    RootFixture fixture;
    ProbeTimer timer;
    timer.onTick = [&timer] { timer.stopTimer(); };
    timer.startTimer (100);
    fixture.fake.now += 100;
    fixture.root->onPoll();
    CHECK (timer.calls == 1);
    CHECK_FALSE (timer.isTimerRunning());
    fixture.fake.now += 1000;
    fixture.root->onPoll();
    CHECK (timer.calls == 1);
}

TEST_CASE ("timer: deleting a timer inside its callback is safe")
{
    RootFixture fixture;
    auto timer = std::make_unique<ProbeTimer>();
    ProbeTimer* raw = timer.get();
    raw->onTick = [&timer, raw] { timer.reset(); CHECK (raw != nullptr); };
    raw->startTimer (100);
    fixture.fake.now += 100;
    fixture.root->onPoll();
    CHECK (timer == nullptr);
    fixture.fake.now += 1000;
    fixture.root->onPoll();
}

TEST_CASE ("timer: a self-restart inside the callback does not fire in the same pass")
{
    RootFixture fixture;
    ProbeTimer timer;
    timer.onTick = [&timer, &fixture]
    {
        if (timer.calls == 1)
        {
            timer.startTimer (50);
        }
        (void) fixture;
    };
    timer.startTimer (100);
    fixture.fake.now += 100;
    fixture.root->onPoll();
    CHECK (timer.calls == 1);
    CHECK (timer.isTimerRunning());
    CHECK (fixture.root->millisecondsUntilNextTimer() == 50);

    fixture.fake.now += 50;
    fixture.root->onPoll();
    CHECK (timer.calls == 2);
    timer.stopTimer();
}

TEST_CASE ("timer: nested onPoll inside a timer callback is not re-entered")
{
    RootFixture fixture;
    ProbeTimer timer;
    int nestedPolls = 0;
    timer.onTick = [&fixture, &nestedPolls]
    {
        ++nestedPolls;
        fixture.root->onPoll();
    };
    timer.startTimer (100);
    fixture.fake.now += 100;
    fixture.root->onPoll();
    CHECK (timer.calls == 1);
    CHECK (nestedPolls == 1);
    timer.stopTimer();
}

// --- posted work ----------------------------------------------------------

TEST_CASE ("posted work: FIFO order through onPoll")
{
    RootFixture fixture;
    std::vector<int> order;
    fixture.root->post ([&order] { order.push_back (1); });
    fixture.root->post ([&order] { order.push_back (2); });
    fixture.root->post ([&order] { order.push_back (3); });
    CHECK (order.empty());
    fixture.root->onPoll();
    CHECK (order == std::vector<int> { 1, 2, 3 });
}

TEST_CASE ("posted work: a post from inside a lambda runs in the next poll, not nested")
{
    RootFixture fixture;
    std::vector<int> order;
    fixture.root->post ([&]
    {
        order.push_back (1);
        fixture.root->post ([&] { order.push_back (2); });
        order.push_back (3);
    });
    fixture.root->onPoll();
    CHECK (order == std::vector<int> { 1, 3 });
    fixture.root->onPoll();
    CHECK (order == std::vector<int> { 1, 3, 2 });
}

TEST_CASE ("posted work: posts from another thread arrive intact and in order")
{
    RootFixture fixture;
    std::vector<int> order;
    std::thread worker ([&fixture, &order]
    {
        for (int i = 0; i < 10; ++i)
        {
            fixture.root->post ([&fixture, i, &order] { order.push_back (i); });
        }
    });
    worker.join();
    fixture.root->onPoll();
    REQUIRE (order.size() == 10);
    for (int i = 0; i < 10; ++i)
    {
        CHECK (order[static_cast<std::size_t> (i)] == i);
    }
}

TEST_CASE ("posted work: a null function is ignored")
{
    RootFixture fixture;
    fixture.root->post ({});
    CHECK (fixture.backend.posted.empty());
    fixture.root->onPoll();
}

// --- focus, keys and text input -------------------------------------------

TEST_CASE ("focus: grabKeyboardFocus requires setWantsKeyboardFocus and fires focusLost then focusGained")
{
    RootFixture fixture;
    Probe a;
    Probe b;
    Probe noFocus;
    addRootChild (fixture, a, 0, 0, 20, 20);
    addRootChild (fixture, b, 30, 0, 20, 20);
    addRootChild (fixture, noFocus, 60, 0, 20, 20);
    a.setWantsKeyboardFocus (true);
    b.setWantsKeyboardFocus (true);

    noFocus.grabKeyboardFocus();
    CHECK (fixture.root->getFocusedComponent() == nullptr);
    CHECK_FALSE (noFocus.hasKeyboardFocus());

    a.grabKeyboardFocus();
    CHECK (fixture.root->getFocusedComponent() == &a);
    CHECK (a.hasKeyboardFocus());
    CHECK (a.focusGains == 1);
    CHECK (a.focusLosses == 0);

    b.grabKeyboardFocus();
    CHECK (fixture.root->getFocusedComponent() == &b);
    CHECK (b.hasKeyboardFocus());
    CHECK_FALSE (a.hasKeyboardFocus());
    CHECK (a.focusLosses == 1);
    CHECK (b.focusGains == 1);
    CHECK (a.log == std::vector<std::string> { "focusGain", "focusLoss" });
}

TEST_CASE ("focus: giveAwayKeyboardFocus clears focus with focusLost")
{
    RootFixture fixture;
    Probe p;
    addRootChild (fixture, p, 0, 0, 20, 20);
    p.setWantsKeyboardFocus (true);
    p.grabKeyboardFocus();
    CHECK (p.hasKeyboardFocus());

    p.giveAwayKeyboardFocus();
    CHECK_FALSE (p.hasKeyboardFocus());
    CHECK (p.focusLosses == 1);
    CHECK (fixture.root->getFocusedComponent() == nullptr);

    p.giveAwayKeyboardFocus();
    CHECK (p.focusLosses == 1);
}

TEST_CASE ("keys: bubbling from the focused component to ancestors stops when keyPressed returns true")
{
    RootFixture fixture;
    Probe parent;
    addRootChild (fixture, parent, 0, 0, 100, 100);
    Probe child;
    parent.addAndMakeVisible (child);
    child.setBounds (10, 10, 30, 30);
    child.setWantsKeyboardFocus (true);
    child.grabKeyboardFocus();

    parent.handledKeys = true;
    fixture.root->onKey (gc::Key::enter);
    CHECK (child.keyPressedCalls == 1);
    CHECK (parent.keyPressedCalls == 1);

    child.handledKeys = true;
    fixture.root->onKey (gc::Key::enter);
    CHECK (child.keyPressedCalls == 2);
    CHECK (parent.keyPressedCalls == 1);
}

TEST_CASE ("text input: onTextInput goes to the focused component only")
{
    RootFixture fixture;
    Probe a;
    Probe b;
    addRootChild (fixture, a, 0, 0, 20, 20);
    addRootChild (fixture, b, 30, 0, 20, 20);
    a.setWantsKeyboardFocus (true);
    b.setWantsKeyboardFocus (true);

    fixture.root->onTextInput ("ignored");
    CHECK (a.textReceived.empty());
    CHECK (b.textReceived.empty());

    a.grabKeyboardFocus();
    fixture.root->onTextInput ("hello");
    CHECK (a.textReceived == "hello");
    CHECK (b.textReceived.empty());
}

TEST_CASE ("root: constructing loads system fonts through Backend::systemFont and logs the report")
{
    RootFixture fixture;
    CHECK (fixture.backend.fontCalls == 4);
    CHECK (gc::Font::systemFontsLoaded());
    bool sawSansLine = false;
    for (const std::string& line : fixture.logs)
    {
        if (line.find ("sans plain:") != std::string::npos)
        {
            sawSansLine = true;
        }
    }
    CHECK (sawSansLine);
}

// --- TextEditor: editing --------------------------------------------------

TEST_CASE ("text editor: onTextInput inserts text and fires onTextChange; backspace and del")
{
    RootFixture fixture;
    gc::TextEditor editor;
    fixture.rootComponent.addAndMakeVisible (editor);
    editor.setBounds (0, 0, 200, 30);
    editor.setFont (gc::Font (12.0f));
    int changes = 0;
    editor.onTextChange = [&changes] { ++changes; };
    editor.grabKeyboardFocus();

    fixture.root->onTextInput ("Gri");
    CHECK (currentText (editor) == "Gri");
    CHECK (changes == 1);
    CHECK (editor.getCaretPosition() == 3);

    fixture.root->onKey (gc::Key::backspace);
    CHECK (currentText (editor) == "Gr");
    CHECK (changes == 2);
    CHECK (editor.getCaretPosition() == 2);

    fixture.root->onKey (gc::Key::left);
    CHECK (editor.getCaretPosition() == 1);
    fixture.root->onKey (gc::Key::del);
    CHECK (currentText (editor) == "G");
    CHECK (changes == 3);
    CHECK (editor.getCaretPosition() == 1);
}

TEST_CASE ("text editor: left/right/home/end move the caret and clear the selection")
{
    RootFixture fixture;
    gc::TextEditor editor;
    fixture.rootComponent.addAndMakeVisible (editor);
    editor.setBounds (0, 0, 200, 30);
    editor.grabKeyboardFocus();
    editor.setText ("abcd");
    CHECK (editor.getCaretPosition() == 4);

    editor.keyPressed (gc::Key::left);
    CHECK (editor.getCaretPosition() == 3);
    editor.keyPressed (gc::Key::left);
    CHECK (editor.getCaretPosition() == 2);
    editor.keyPressed (gc::Key::home);
    CHECK (editor.getCaretPosition() == 0);
    editor.keyPressed (gc::Key::right);
    CHECK (editor.getCaretPosition() == 1);
    editor.keyPressed (gc::Key::end);
    CHECK (editor.getCaretPosition() == 4);

    editor.selectAll();
    CHECK (editor.getSelectionStart() == 0);
    CHECK (editor.getSelectionEnd() == 4);
    editor.keyPressed (gc::Key::left);
    CHECK (editor.getCaretPosition() == 0);
    CHECK (editor.getSelectionEnd() == editor.getSelectionStart());
}

TEST_CASE ("text editor: selectAll then typing replaces everything")
{
    RootFixture fixture;
    gc::TextEditor editor;
    fixture.rootComponent.addAndMakeVisible (editor);
    editor.setBounds (0, 0, 200, 30);
    editor.grabKeyboardFocus();

    editor.setText ("Hello");
    editor.selectAll();
    fixture.root->onTextInput ("X");
    CHECK (currentText (editor) == "X");
    CHECK (editor.getCaretPosition() == 1);
    CHECK (editor.getSelectionStart() == editor.getSelectionEnd());
}

TEST_CASE ("text editor: setText(send) notifies, enter and escape callbacks, focus loss stops text input")
{
    RootFixture fixture;
    gc::TextEditor editor;
    fixture.rootComponent.addAndMakeVisible (editor);
    editor.setBounds (0, 0, 200, 30);

    int changes = 0;
    int returns = 0;
    int escapes = 0;
    int focusLosses = 0;
    editor.onTextChange = [&changes] { ++changes; };
    editor.onReturnKey = [&returns] { ++returns; };
    editor.onEscapeKey = [&escapes] { ++escapes; };
    editor.onFocusLost = [&focusLosses] { ++focusLosses; };

    editor.setText ("A", true);
    CHECK (changes == 1);
    editor.setText ("A", true);
    CHECK (changes == 1);
    editor.setText ("B", false);
    CHECK (changes == 1);

    editor.grabKeyboardFocus();
    CHECK (fixture.backend.startTextInputCount == 1);
    fixture.root->onKey (gc::Key::enter);
    CHECK (returns == 1);
    CHECK (currentText (editor) == "B");
    fixture.root->onKey (gc::Key::escape);
    CHECK (escapes == 1);

    editor.giveAwayKeyboardFocus();
    CHECK (fixture.backend.stopTextInputCount == 1);
    CHECK (focusLosses == 1);

    CHECK (editor.keyPressed (gc::Key::tab));
}

// --- TextEditor: touch and paint ------------------------------------------

TEST_CASE ("text editor: tap places the caret at the nearest glyph boundary")
{
    RootFixture fixture;
    gc::TextEditor editor;
    fixture.rootComponent.addAndMakeVisible (editor);
    editor.setBounds (0, 0, 200, 30);
    const gc::Font font (12.0f);
    editor.setFont (font);
    editor.setText ("Grid");
    editor.setIndents (4, 2);

    const int boundary1 = static_cast<int> (std::lround (static_cast<double> (font.getStringWidth (gc::String ("G")))));
    fixture.root->onPointerDown (0, 4.0f + static_cast<float> (boundary1), 10.0f, 1000);
    fixture.root->onPointerUp (0, 4.0f + static_cast<float> (boundary1), 10.0f, 1010);
    CHECK (editor.getCaretPosition() == 1);

    fixture.root->onPointerDown (0, 4.0f, 10.0f, 5000);
    fixture.root->onPointerUp (0, 4.0f, 10.0f, 5010);
    CHECK (editor.getCaretPosition() == 0);

    fixture.root->onPointerDown (0, 190.0f, 10.0f, 9000);
    fixture.root->onPointerUp (0, 190.0f, 10.0f, 9010);
    CHECK (editor.getCaretPosition() == 4);
}

TEST_CASE ("text editor: double tap selects the word")
{
    RootFixture fixture;
    gc::TextEditor editor;
    fixture.rootComponent.addAndMakeVisible (editor);
    editor.setBounds (0, 0, 200, 30);
    const gc::Font font (12.0f);
    editor.setFont (font);
    editor.setText ("Hello world");
    editor.setIndents (4, 2);

    const int x = 4 + static_cast<int> (std::lround (static_cast<double> (font.getStringWidth (gc::String ("Hello wo")))));
    fixture.root->onPointerDown (0, static_cast<float> (x), 10.0f, 1000);
    fixture.root->onPointerUp (0, static_cast<float> (x), 10.0f, 1010);
    CHECK (editor.getSelectionStart() == editor.getSelectionEnd());

    fixture.root->onPointerDown (0, static_cast<float> (x), 10.0f, 1100);
    fixture.root->onPointerUp (0, static_cast<float> (x), 10.0f, 1110);
    CHECK (editor.getSelectionStart() == 6);
    CHECK (editor.getSelectionEnd() == 11);
    CHECK (editor.getCaretPosition() == 11);
}

TEST_CASE ("text editor: drag extends the selection")
{
    RootFixture fixture;
    gc::TextEditor editor;
    fixture.rootComponent.addAndMakeVisible (editor);
    editor.setBounds (0, 0, 200, 30);
    const gc::Font font (12.0f);
    editor.setFont (font);
    editor.setText ("Hello");
    editor.setIndents (4, 2);

    const int boundary3 = static_cast<int> (std::lround (static_cast<double> (font.getStringWidth (gc::String ("Hel")))));
    fixture.root->onPointerDown (0, 4.0f, 10.0f, 1000);
    fixture.root->onPointerMove (0, 4.0f + static_cast<float> (boundary3), 10.0f, 1010);
    fixture.root->onPointerUp (0, 4.0f + static_cast<float> (boundary3), 10.0f, 1020);
    CHECK (editor.getSelectionStart() == 0);
    CHECK (editor.getSelectionEnd() == 3);
    CHECK (editor.getCaretPosition() == 3);
}

TEST_CASE ("text editor: placeholder paints when empty and unfocused only")
{
    gc::test::installTestFonts();
    gc::TextEditor editor;
    editor.setBounds (0, 0, 160, 30);
    editor.setFont (gc::Font (14.0f));
    editor.setColour (gc::TextEditor::backgroundColourId, gc::Colour (0xFF102030u));
    editor.setColour (gc::TextEditor::outlineColourId, gc::Colour (0xFF102030u));
    editor.setColour (gc::TextEditor::focusedOutlineColourId, gc::Colour (0xFF102030u));
    editor.setColour (gc::TextEditor::textColourId, gc::Colour (0xFF00FF00u));
    editor.setTextToShowWhenEmpty ("Hi", gc::Colour (0xFFFF0000u));
    editor.setText ("");

    gc::Image unfocused (160, 30);
    gc::Graphics g1 (unfocused);
    editor.paint (g1);
    CHECK (hasPixelChannelAbove (unfocused, 5, 3, 155, 27, 0x80, 0, 0));

    RootFixture fixture;
    fixture.rootComponent.addAndMakeVisible (editor);
    editor.grabKeyboardFocus();
    gc::Image focused (160, 30);
    gc::Graphics g2 (focused);
    editor.paint (g2);
    CHECK_FALSE (hasPixelChannelAbove (focused, 5, 3, 155, 27, 0x80, 0, 0));
}

TEST_CASE ("text editor: setIndents moves the text box, colours drive paint, focus starts text input")
{
    RootFixture fixture;
    gc::TextEditor editor;
    fixture.rootComponent.addAndMakeVisible (editor);
    editor.setBounds (0, 0, 160, 40);
    editor.setFont (gc::Font (12.0f));
    editor.setColour (gc::TextEditor::backgroundColourId, gc::Colour (0xFF102030u));
    editor.setColour (gc::TextEditor::outlineColourId, gc::Colour (0xFFFF0000u));
    editor.setColour (gc::TextEditor::focusedOutlineColourId, gc::Colour (0xFFFF0000u));
    editor.setColour (gc::TextEditor::textColourId, gc::Colour (0xFF00FF00u));
    editor.setColour (gc::TextEditor::highlightColourId, gc::Colour (0xFF0000FFu));
    editor.setIndents (10, 5);
    editor.setText ("abc");
    editor.selectAll();

    gc::Image image (160, 40);
    gc::Graphics graphics (image);
    editor.paint (graphics);
    CHECK (image.getPixelAt (0, 0).getARGB() == 0xFFFF0000u);
    CHECK (image.getPixelAt (1, 20).getARGB() == 0xFF102030u);
    CHECK (hasPixelChannelAbove (image, 10, 5, 60, 35, 0, 0, 250));

    editor.grabKeyboardFocus();
    CHECK (fixture.backend.startTextInputCount == 1);
    editor.giveAwayKeyboardFocus();
    CHECK (fixture.backend.stopTextInputCount == 1);
}

// --- Viewport -------------------------------------------------------------

namespace
{
struct ViewportFixture
{
    RootFixture root;
    Probe viewportHost;
    gc::Viewport viewport;
    Probe content;

    ViewportFixture()
    {
        root.rootComponent.addAndMakeVisible (viewport);
        viewport.setBounds (10, 10, 100, 100);
        content.setBounds (0, 0, 50, 300);
        viewport.setViewedComponent (&content);
    }
};
} // namespace

TEST_CASE ("viewport: scroll range clamps and getViewArea tracks viewY")
{
    ViewportFixture f;
    CHECK (f.viewport.getMaximumScrollY() == 200);
    CHECK (f.viewport.getViewPositionY() == 0);
    CHECK (f.viewport.getViewArea() == gc::Rect<int> (0, 0, 56, 100));
    CHECK (f.viewport.getMaximumVisibleWidth() == 56);
    CHECK (f.viewport.getVisibleAreaHeight() == 100);

    f.viewport.setViewPosition (0, 500);
    CHECK (f.viewport.getViewPositionY() == 200);
    CHECK (f.viewport.getViewArea() == gc::Rect<int> (0, 200, 56, 100));

    f.viewport.setViewPosition (0, -50);
    CHECK (f.viewport.getViewPositionY() == 0);
    CHECK (f.viewport.canScrollVertically());
    CHECK_FALSE (f.viewport.canScrollHorizontally());
}

TEST_CASE ("viewport: thumb height is at least 44 and proportional; thumb drag sets viewY and fires callback")
{
    ViewportFixture f;
    int notifications = 0;
    f.viewport.onVisibleAreaChanged = [&notifications] { ++notifications; };

    const gc::Rect<int> thumb0 = f.viewport.getThumbBounds();
    CHECK (thumb0.x == 56);
    CHECK (thumb0.w == 44);
    CHECK (thumb0.h == 44);
    CHECK (thumb0.y == 0);

    f.viewport.setViewPositionY (200);
    const gc::Rect<int> thumbEnd = f.viewport.getThumbBounds();
    CHECK (thumbEnd.y == 56);
    CHECK (notifications == 1);

    f.viewport.setViewPositionY (0);
    notifications = 0;
    // Root coordinates: viewport at (10,10); thumb column local x 56..100 -> root x 66..110.
    f.root.root->onPointerDown (0, 80.0f, 20.0f, 1000); // local (70,10) in the thumb (grab offset 10)
    CHECK (f.viewport.getViewPositionY() == 0);
    f.root.root->onPointerMove (0, 80.0f, 48.0f, 1010); // local y 38 -> thumbTop 28 -> viewY 100
    f.root.root->onPointerUp (0, 80.0f, 48.0f, 1020);
    CHECK (f.viewport.getViewPositionY() == 100);
    CHECK (notifications >= 1);

    f.viewport.setScrollBarThickness (30);
    CHECK (f.viewport.getMaximumVisibleWidth() == 70);
    CHECK (f.viewport.getScrollBarThickness() == 30);
}

TEST_CASE ("viewport: wheel scrolls by singleStepY times deltaY and bubbles from content")
{
    ViewportFixture f;
    f.viewport.setSingleStepSizes (10, 20);
    CHECK (f.viewport.getSingleStepSizeY() == 20);

    // Wheel over the content: content receives it first, then the viewport scrolls.
    f.root.root->onWheel (30.0f, 30.0f, 0.0f, -1.0f);
    CHECK (f.content.wheels == 1);
    CHECK (f.viewport.getViewPositionY() == 20);

    f.root.root->onWheel (30.0f, 30.0f, 0.0f, 2.0f);
    CHECK (f.viewport.getViewPositionY() == 0);

    f.root.root->onWheel (30.0f, 30.0f, 0.0f, -100.0f);
    CHECK (f.viewport.getViewPositionY() == 200);
}

TEST_CASE ("viewport: drag on content never scrolls; content x is 0 and y is -viewY")
{
    ViewportFixture f;
    f.viewport.setViewPositionY (50);
    CHECK (f.content.getX() == 0);
    CHECK (f.content.getY() == -50);

    f.root.root->onPointerDown (0, 30.0f, 30.0f, 1000);
    f.root.root->onPointerMove (0, 30.0f, 90.0f, 1010);
    f.root.root->onPointerUp (0, 30.0f, 90.0f, 1020);
    CHECK (f.viewport.getViewPositionY() == 50);
    CHECK (f.content.drags == 1);
}

TEST_CASE ("viewport: getMaximumVisibleWidth is width minus thickness and scrollbar hidden gives full width")
{
    ViewportFixture f;
    CHECK (f.viewport.getMaximumVisibleWidth() == 56);
    f.viewport.setScrollBarsShown (false, false);
    CHECK (f.viewport.getMaximumVisibleWidth() == 100);
    CHECK_FALSE (f.viewport.canScrollVertically());
    CHECK (f.viewport.getThumbBounds().isEmpty());
    f.viewport.setScrollBarsShown (true, false);
    CHECK (f.viewport.getMaximumVisibleWidth() == 56);
    CHECK (f.viewport.canScrollVertically());
}

TEST_CASE ("viewport: click off the thumb centres it at the pointer")
{
    ViewportFixture f;
    // Thumb spans local y 0..44. Click at local y 80 (root y 90): centres thumb there
    // -> thumbTop 80 - 22 = 58, clamped to span 56 -> viewY 200.
    f.root.root->onPointerDown (0, 80.0f, 90.0f, 1000);
    CHECK (f.viewport.getViewPositionY() == 200);
    f.root.root->onPointerUp (0, 80.0f, 90.0f, 1010);

    f.viewport.setViewPositionY (0);
    // Click at local y 20 (inside thumb): grab offset 20; drag to local y 40 -> no move? thumbTop 20.
    f.root.root->onPointerDown (0, 80.0f, 30.0f, 2000);
    f.root.root->onPointerMove (0, 80.0f, 50.0f, 2010); // local y 40, grab offset 20 -> thumbTop 20
    f.root.root->onPointerMove (0, 80.0f, 78.0f, 2020); // local y 68 -> thumbTop 48 -> viewY round(200*48/56)=171
    f.root.root->onPointerUp (0, 80.0f, 78.0f, 2030);
    CHECK (f.viewport.getViewPositionY() == 171);
}

// --- Story 47 additions -----------------------------------------------

TEST_CASE ("story 47 viewport: content that fits shows no bar and gives full width")
{
    RootFixture f;
    gc::Viewport viewport;
    Probe content;
    f.rootComponent.addAndMakeVisible (viewport);
    viewport.setBounds (10, 10, 100, 100);
    content.setBounds (0, 0, 50, 40); // shorter than the viewport
    viewport.setViewedComponent (&content);
    CHECK (viewport.getMaximumScrollY() == 0);
    CHECK (viewport.getMaximumVisibleWidth() == 100);
    CHECK (viewport.getThumbBounds().isEmpty());
    CHECK_FALSE (viewport.canScrollVertically());

    int notifications = 0;
    viewport.onVisibleAreaChanged = [&notifications] { ++notifications; };
    // Growing the content past the viewport raises the bar and narrows the view.
    content.setBounds (0, 0, 50, 300);
    CHECK (viewport.getMaximumVisibleWidth() == 56);
    CHECK (notifications == 1);

    // Resizing the viewport notifies when the visible area changes.
    viewport.setBounds (10, 10, 120, 100);
    CHECK (notifications == 2);
    CHECK (viewport.getMaximumVisibleWidth() == 76);
}

TEST_CASE ("story 47 viewport: childBoundsChanged re-clamps viewY")
{
    RootFixture f;
    gc::Viewport viewport;
    Probe content;
    f.rootComponent.addAndMakeVisible (viewport);
    viewport.setBounds (10, 10, 100, 100);
    content.setBounds (0, 0, 50, 300);
    viewport.setViewedComponent (&content);
    viewport.setViewPositionY (200);
    CHECK (viewport.getViewPositionY() == 200);

    content.setBounds (0, 0, 50, 150); // max scroll 50
    CHECK (viewport.getViewPositionY() == 50);
    CHECK (content.getY() == -50);
}

TEST_CASE ("story 47 focus: a pointer-down moves focus to the nearest focus-wanting component or clears it")
{
    RootFixture f;
    Probe editor;
    Probe other;
    f.rootComponent.addAndMakeVisible (editor);
    f.rootComponent.addAndMakeVisible (other);
    editor.setBounds (0, 0, 20, 20);
    other.setBounds (30, 0, 20, 20);
    editor.setWantsKeyboardFocus (true);

    editor.grabKeyboardFocus();
    CHECK (editor.hasKeyboardFocus());

    // A tap on a plain component clears focus (focusLost fires on the editor).
    f.root->onPointerDown (0, 40.0f, 10.0f, 1000);
    f.root->onPointerUp (0, 40.0f, 10.0f, 1010);
    CHECK (f.root->getFocusedComponent() == nullptr);
    CHECK (editor.focusLosses == 1);

    // A tap on a child of the focus-wanting component focuses the ancestor.
    f.root->onPointerDown (0, 10.0f, 10.0f, 2000);
    f.root->onPointerUp (0, 10.0f, 10.0f, 2010);
    CHECK (f.root->getFocusedComponent() == &editor);
    CHECK (editor.hasKeyboardFocus());
}

TEST_CASE ("story 47 text editor: focused IME range read and replace")
{
    RootFixture f;
    gc::TextEditor editor;
    f.rootComponent.addAndMakeVisible (editor);
    editor.setBounds (0, 0, 200, 30);
    editor.setText ("Hello");
    editor.selectAll();
    editor.grabKeyboardFocus();

    gc::String text;
    int start = -1;
    int end = -1;
    CHECK (f.root->focusedTextForInput (text, start, end));
    CHECK (text == "Hello");
    CHECK (start == 0);
    CHECK (end == 5);

    f.root->replaceFocusedTextForInput (0, 5, "Hi");
    CHECK (editor.getText() == "Hi");
    CHECK (editor.getCaretPosition() == 2);
    CHECK (f.root->focusedTextForInput (text, start, end));
    CHECK (text == "Hi");

    // The IME selects a range before replacing it (setHighlightedRegion then
    // insertTextAtCaret on the Android peer).
    f.root->setFocusedTextInputSelection (0, 1);
    CHECK (f.root->focusedTextForInput (text, start, end));
    CHECK (start == 0);
    CHECK (end == 1);
    f.root->replaceFocusedTextForInput (start, end, "Yo");
    CHECK (editor.getText() == "Yoi");

    // No focus: the read refuses and the replace is inert.
    f.root->onPointerDown (0, 50.0f, 100.0f, 1000);
    f.root->onPointerUp (0, 50.0f, 100.0f, 1010);
    CHECK_FALSE (f.root->focusedTextForInput (text, start, end));
    f.root->replaceFocusedTextForInput (0, 2, "X");
    CHECK (editor.getText() == "Yoi");
}

TEST_CASE ("story 47 text editor: replaceTextForInput replaces a middle range and notifies once")
{
    RootFixture f;
    gc::TextEditor editor;
    f.rootComponent.addAndMakeVisible (editor);
    editor.setBounds (0, 0, 200, 30);
    editor.setText ("abcdef");
    int changes = 0;
    editor.onTextChange = [&changes] { ++changes; };
    editor.replaceTextForInput (2, 4, "XY");
    CHECK (editor.getText() == "abXYef");
    CHECK (changes == 1);
    CHECK (editor.getCaretPosition() == 4);
    editor.replaceTextForInput (4, 4, "");
    CHECK (changes == 1);
    editor.replaceTextForInput (0, 0, "Z");
    CHECK (editor.getText() == "ZabXYef");
    CHECK (changes == 2);
}
} // TEST_SUITE

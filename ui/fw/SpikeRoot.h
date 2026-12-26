// Story 41 (Epic 3 P1): the first version of the blueprint 1.3 shared root
// and SpikeRoot::Backend. Story 46 extends this with the Component tree and Timer
// while keeping these entry points; the spike card is throwaway.

#pragma once

#include "ui/fw/PixelBuffer.h"
#include "ui/fw/SpikeCanvas.h"

#include <chrono>
#include <cstdint>
#include <deque>
#include <functional>
#include <string>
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

class SpikeRoot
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

        // Additive versus blueprint 1.3: the descriptor for the D41-c font log
        // and the TTC collection index handed to stb_truetype.
        virtual bool systemFont (bool monospace, bool bold,
                                 std::vector<std::uint8_t>& bytes,
                                 std::string& descriptor, int& faceIndex) = 0;
    };

    // Spike stand-in for story 46's Component root.
    struct Content
    {
        virtual ~Content() = default;

        virtual void resized (int logicalW, int logicalH, float scale) = 0;
        virtual void paint (SpikeCanvas& canvas) = 0;
        virtual void pointerDown (int pointer, float x, float y, std::int64_t wallMs) = 0;
        virtual void pointerMove (int pointer, float x, float y, std::int64_t wallMs) = 0;
        virtual void pointerUp (int pointer, float x, float y, std::int64_t wallMs) = 0;
        virtual void magnify (float x, float y, float factor, std::int64_t wallMs) = 0;
        virtual void wheel (float x, float y, float dx, float dy) = 0;
        virtual void textInput (const char* utf8) = 0;
        virtual void key (Key key) = 0;
    };

    SpikeRoot (Backend& backend, Content& content, std::function<void (const char*)> logSink = {});
    ~SpikeRoot();

    SpikeRoot (const SpikeRoot&) = delete;
    SpikeRoot& operator= (const SpikeRoot&) = delete;

    // Blueprint 1.3 entry points. Coordinates are logical; wallMs is the
    // wall-clock millisecond stamp taken when the host dispatched the event.
    void onPointerDown (int pointer, float x, float y, std::int64_t wallMs);
    void onPointerMove (int pointer, float x, float y, std::int64_t wallMs);
    void onPointerUp (int pointer, float x, float y, std::int64_t wallMs);
    void onMagnify (float x, float y, float scaleFactor, std::int64_t wallMs);
    void onWheel (float x, float y, float deltaX, float deltaY);
    void onResize (int physicalWidth, int physicalHeight);
    void onTextInput (const char* utf8);
    void onKey (Key key);
    void onFrame();
    void post (std::function<void()> fn);

    // Additive for the spike.
    void onScaleFactorChanged (float newScale);
    void onPoll();
    void repaint();
    void repaint (float x, float y, float w, float h);
    void setSafeAreaBottom (float logicalBottom);
    void setTextInputActive (bool active);
    void runBench (const std::string& mode, int frames, std::function<void()> done = {});
    void setFrameLogging (bool enabled);

    int logicalWidth() const { return logicalW; }
    int logicalHeight() const { return logicalH; }
    float scaleFactor() const { return scale; }
    float safeAreaBottom() const { return safeBottom; }
    bool wantsFrame() const { return frameRequested; }

private:
    void recomputeLogicalSize();
    void maybeRequestFrame();
    void markDirtyPhysical (int x, int y, int w, int h);
    void logLine (const std::string& line) const;
    void logf (const char* fmt, ...) const;
    void finishBenchFrame (double paintMs, double presentMs, double intervalMs);
    void logBenchSummary();

    Backend& backend;
    Content& content;
    std::function<void (const char*)> logSink;

    SpikeCanvas canvas;
    std::vector<std::uint32_t> pixels;

    int physW = 0;
    int physH = 0;
    int logicalW = 0;
    int logicalH = 0;
    float scale = 1.0f;
    float safeBottom = 0.0f;

    bool dirty = false;
    int dirtyX = 0;
    int dirtyY = 0;
    int dirtyW = 0;
    int dirtyH = 0;
    bool frameRequested = false;

    bool inPoll = false;
    std::deque<std::function<void()>> postedWork;

    bool frameLogging = false;
    int frameLogCounter = 0;
    bool haveLastFrame = false;
    std::chrono::steady_clock::time_point lastFrameEnd {};

    bool benchActive = false;
    std::string benchMode;
    int benchTarget = 0;
    int benchCount = 0;
    std::vector<double> benchPaint;
    std::vector<double> benchPresent;
    std::vector<double> benchInterval;
    std::function<void()> benchDone;
};
}

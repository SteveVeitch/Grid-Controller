// Story 41 (Epic 3 P1): the first Root implementation (see Root.h).

#include "ui/fw/SpikeRoot.h"

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <utility>

namespace gc
{
namespace
{
double toMs (std::chrono::steady_clock::duration d)
{
    return std::chrono::duration<double, std::milli> (d).count();
}

double percentile (std::vector<double> values, double fraction)
{
    if (values.empty())
        return 0.0;

    std::sort (values.begin(), values.end());
    const double pos = fraction * static_cast<double> (values.size() - 1);
    const auto index = static_cast<std::size_t> (std::lround (pos));
    return values[std::min (index, values.size() - 1)];
}

double maxValue (const std::vector<double>& values)
{
    if (values.empty())
        return 0.0;

    return *std::max_element (values.begin(), values.end());
}
} // namespace

SpikeRoot::SpikeRoot (Backend& backendIn, Content& contentIn, std::function<void (const char*)> logSinkIn)
    : backend (backendIn), content (contentIn), logSink (std::move (logSinkIn))
{
    static const char* const faceNames[] = { "sans", "sans-bold", "mono" };
    for (int face = 0; face < 3; ++face)
    {
        const bool monospace = face == 2;
        const bool bold = face == 1;
        std::vector<std::uint8_t> bytes;
        std::string descriptor;
        int faceIndex = 0;
        if (backend.systemFont (monospace, bold, bytes, descriptor, faceIndex) && ! bytes.empty())
        {
            if (! canvas.addFont (face, bytes.data(), bytes.size(), faceIndex))
                logf ("host-spike: font face=%s load=failed source=%s bytes=%d",
                      faceNames[face], descriptor.c_str(), static_cast<int> (bytes.size()));
        }
        else
        {
            logf ("host-spike: font face=%s resolve=failed", faceNames[face]);
        }
    }
}

SpikeRoot::~SpikeRoot() = default;

void SpikeRoot::onPointerDown (int pointer, float x, float y, std::int64_t wallMs)
{
    content.pointerDown (pointer, x, y, wallMs);
}

void SpikeRoot::onPointerMove (int pointer, float x, float y, std::int64_t wallMs)
{
    content.pointerMove (pointer, x, y, wallMs);
}

void SpikeRoot::onPointerUp (int pointer, float x, float y, std::int64_t wallMs)
{
    content.pointerUp (pointer, x, y, wallMs);
}

void SpikeRoot::onMagnify (float x, float y, float scaleFactor, std::int64_t wallMs)
{
    content.magnify (x, y, scaleFactor, wallMs);
}

void SpikeRoot::onWheel (float x, float y, float deltaX, float deltaY)
{
    content.wheel (x, y, deltaX, deltaY);
}

void SpikeRoot::onTextInput (const char* utf8)
{
    if (utf8 != nullptr)
        content.textInput (utf8);
}

void SpikeRoot::onKey (Key key)
{
    content.key (key);
}

void SpikeRoot::recomputeLogicalSize()
{
    if (physW <= 0 || physH <= 0)
        return;

    logicalW = std::max (1, static_cast<int> (std::lround (static_cast<double> (physW) / scale)));
    logicalH = std::max (1, static_cast<int> (std::lround (static_cast<double> (physH) / scale)));
    content.resized (logicalW, logicalH, scale);
}

void SpikeRoot::onScaleFactorChanged (float newScale)
{
    if (! (newScale > 0.01f) || std::fabs (newScale - scale) < 0.0001f)
        return;

    scale = newScale;
    if (physW > 0 && physH > 0)
    {
        canvas.setTarget (pixels.data(), physW, physH, scale);
        recomputeLogicalSize();
        markDirtyPhysical (0, 0, physW, physH);
        maybeRequestFrame();
    }
}

void SpikeRoot::onResize (int physicalWidth, int physicalHeight)
{
    const int w = std::max (1, physicalWidth);
    const int h = std::max (1, physicalHeight);

    if (w != physW || h != physH || pixels.size() != static_cast<std::size_t> (w) * static_cast<std::size_t> (h))
    {
        physW = w;
        physH = h;
        pixels.assign (static_cast<std::size_t> (w) * static_cast<std::size_t> (h), 0xFF000000u);
    }

    canvas.setTarget (pixels.data(), physW, physH, scale);
    recomputeLogicalSize();
    markDirtyPhysical (0, 0, physW, physH);
    maybeRequestFrame();
}

void SpikeRoot::setSafeAreaBottom (float logicalBottom)
{
    if (std::fabs (logicalBottom - safeBottom) < 0.5f)
        return;

    safeBottom = std::max (0.0f, logicalBottom);
    repaint();
}

void SpikeRoot::setTextInputActive (bool active)
{
    if (active)
        backend.startTextInput();
    else
        backend.stopTextInput();
}

void SpikeRoot::markDirtyPhysical (int x, int y, int w, int h)
{
    if (physW <= 0 || physH <= 0 || w <= 0 || h <= 0)
        return;

    const int x0 = std::max (0, x);
    const int y0 = std::max (0, y);
    const int x1 = std::min (physW, x + w);
    const int y1 = std::min (physH, y + h);
    if (x1 <= x0 || y1 <= y0)
        return;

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

void SpikeRoot::maybeRequestFrame()
{
    if (physW <= 0 || physH <= 0 || frameRequested)
        return;

    frameRequested = true;
    backend.requestFrame();
}

void SpikeRoot::repaint()
{
    markDirtyPhysical (0, 0, physW, physH);
    maybeRequestFrame();
}

void SpikeRoot::repaint (float x, float y, float w, float h)
{
    const int x0 = static_cast<int> (std::floor (static_cast<double> (x) * scale));
    const int y0 = static_cast<int> (std::floor (static_cast<double> (y) * scale));
    const int x1 = static_cast<int> (std::ceil (static_cast<double> (x + w) * scale));
    const int y1 = static_cast<int> (std::ceil (static_cast<double> (y + h) * scale));
    markDirtyPhysical (x0, y0, x1 - x0, y1 - y0);
    maybeRequestFrame();
}

void SpikeRoot::onFrame()
{
    frameRequested = false;

    if (physW <= 0 || physH <= 0 || ! dirty)
        return;

    const int sx = dirtyX;
    const int sy = dirtyY;
    const int sw = dirtyW;
    const int sh = dirtyH;
    dirty = false;
    dirtyX = 0;
    dirtyY = 0;
    dirtyW = 0;
    dirtyH = 0;

    canvas.setTarget (pixels.data(), physW, physH, scale);
    canvas.setClipPhysical (sx, sy, sw, sh);

    const auto t0 = std::chrono::steady_clock::now();
    content.paint (canvas);
    const auto t1 = std::chrono::steady_clock::now();

    const PixelBuffer buffer { pixels.data(), physW, physH, sx, sy, sw, sh };
    backend.present (buffer);
    const auto t2 = std::chrono::steady_clock::now();

    const double paintMs = toMs (t1 - t0);
    const double presentMs = toMs (t2 - t1);
    double intervalMs = 0.0;
    if (haveLastFrame)
        intervalMs = toMs (t2 - lastFrameEnd);
    lastFrameEnd = t2;
    haveLastFrame = true;

    if (benchActive)
    {
        benchPaint.push_back (paintMs);
        benchPresent.push_back (presentMs);
        benchInterval.push_back (intervalMs);
        ++benchCount;

        const int frameNumber = benchCount;
        if (frameNumber % 10 == 0 || frameNumber == benchTarget)
            logf ("host-spike: frame mode=%s frame=%d paintMs=%.3f presentMs=%.3f intervalMs=%.3f",
                  benchMode.c_str(), frameNumber, paintMs, presentMs, intervalMs);

        if (frameNumber < benchTarget)
        {
            if (benchMode == "dirty")
                repaint (10.0f, 10.0f, 64.0f, 32.0f);
            else
                repaint();
        }
        else
        {
            benchActive = false;
            logBenchSummary();
            if (benchDone)
            {
                auto done = std::move (benchDone);
                benchDone = {};
                done();
            }
        }
    }
    else if (frameLogging)
    {
        ++frameLogCounter;
        if (frameLogCounter % 10 == 0)
            logf ("host-spike: frame mode=interactive paintMs=%.3f presentMs=%.3f intervalMs=%.3f",
                  paintMs, presentMs, intervalMs);
    }
}

void SpikeRoot::logBenchSummary()
{
    const int n = static_cast<int> (benchPaint.size());
    logf ("host-spike: bench mode=%s n=%d "
          "paint p50=%.3f p95=%.3f max=%.3f "
          "present p50=%.3f p95=%.3f max=%.3f "
          "interval p50=%.3f p95=%.3f max=%.3f",
          benchMode.c_str(), n,
          percentile (benchPaint, 0.50), percentile (benchPaint, 0.95), maxValue (benchPaint),
          percentile (benchPresent, 0.50), percentile (benchPresent, 0.95), maxValue (benchPresent),
          percentile (benchInterval, 0.50), percentile (benchInterval, 0.95), maxValue (benchInterval));
}

void SpikeRoot::runBench (const std::string& mode, int frames, std::function<void()> done)
{
    benchMode = mode == "dirty" ? "dirty" : "full";
    benchTarget = std::max (1, frames);
    benchCount = 0;
    benchPaint.clear();
    benchPresent.clear();
    benchInterval.clear();
    benchDone = std::move (done);
    benchActive = true;
    haveLastFrame = false;

    if (benchMode == "dirty")
        repaint (10.0f, 10.0f, 64.0f, 32.0f);
    else
        repaint();
}

void SpikeRoot::setFrameLogging (bool enabled)
{
    frameLogging = enabled;
    if (enabled)
        frameLogCounter = 0;
}

void SpikeRoot::post (std::function<void()> fn)
{
    if (! fn)
        return;

    postedWork.push_back (std::move (fn));
    backend.post ([this]
    {
        onPoll();
    });
}

void SpikeRoot::onPoll()
{
    if (inPoll)
        return;

    inPoll = true;
    std::deque<std::function<void()>> local;
    local.swap (postedWork);
    for (auto& fn : local)
    {
        if (fn)
            fn();
    }
    inPoll = false;

    if (! postedWork.empty())
        backend.post ([this]
        {
            onPoll();
        });
}

void SpikeRoot::logLine (const std::string& line) const
{
    if (logSink)
        logSink (line.c_str());
}

void SpikeRoot::logf (const char* fmt, ...) const
{
    if (! logSink || fmt == nullptr)
        return;

    char buffer[1024];
    std::va_list args;
    va_start (args, fmt);
    const int written = std::vsnprintf (buffer, sizeof (buffer), fmt, args);
    va_end (args);
    if (written <= 0)
        return;

    buffer[sizeof (buffer) - 1] = '\0';
    logSink (buffer);
}
}

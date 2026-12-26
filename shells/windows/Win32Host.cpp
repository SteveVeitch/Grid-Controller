// Story 41 (Epic 3 P1): a Win32 top-level window presenting the throwaway
// host-spike card through ui/fw/Root. Built only with GC_HOST_SPIKE=ON; never
// linked by the default gate (production MainView stays on the old toolkit).

#include "Win32Host.h"

#ifndef NOMINMAX
    #define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
    #define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <windowsx.h>

#include "ui/fw/SpikeRoot.h"
#include "ui/fw/SpikeCard.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace gc::shell::windows
{
namespace
{
constexpr UINT kMsgFrame = WM_APP + 41;
constexpr UINT kMsgPoll = WM_APP + 42;
constexpr int kCompactThreshold = 1160;

std::int64_t wallMsNow()
{
    return std::chrono::duration_cast<std::chrono::milliseconds> (
               std::chrono::system_clock::now().time_since_epoch())
        .count();
}

std::string wideToUtf8 (const std::wstring& wide)
{
    if (wide.empty())
        return {};

    const int size = WideCharToMultiByte (CP_UTF8, 0, wide.c_str(), static_cast<int> (wide.size()),
                                          nullptr, 0, nullptr, nullptr);
    if (size <= 0)
        return {};

    std::string result (static_cast<std::size_t> (size), '\0');
    WideCharToMultiByte (CP_UTF8, 0, wide.c_str(), static_cast<int> (wide.size()),
                         result.data(), size, nullptr, nullptr);
    return result;
}

std::string resolveFontFile (const wchar_t* faceName)
{
    HKEY key = nullptr;
    if (RegOpenKeyExW (HKEY_LOCAL_MACHINE,
                       L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Fonts",
                       0, KEY_READ, &key) != ERROR_SUCCESS)
        return {};

    const std::wstring valueName = std::wstring (faceName) + L" (TrueType)";
    DWORD type = 0;
    DWORD bytes = 0;
    LSTATUS status = RegQueryValueExW (key, valueName.c_str(), nullptr, &type, nullptr, &bytes);
    if (status != ERROR_SUCCESS || bytes == 0 || (type != REG_SZ && type != REG_EXPAND_SZ))
    {
        RegCloseKey (key);
        return {};
    }

    std::wstring file (bytes / sizeof (wchar_t) + 1, L'\0');
    status = RegQueryValueExW (key, valueName.c_str(), nullptr, &type,
                               reinterpret_cast<LPBYTE> (file.data()), &bytes);
    RegCloseKey (key);
    if (status != ERROR_SUCCESS)
        return {};

    while (! file.empty() && file.back() == L'\0')
        file.pop_back();

    wchar_t windowsDir[MAX_PATH] = {};
    const UINT length = GetWindowsDirectoryW (windowsDir, MAX_PATH);
    if (length == 0 || length >= MAX_PATH)
        return wideToUtf8 (file);

    std::wstring full (windowsDir);
    full += L"\\Fonts\\";
    full += file;
    return wideToUtf8 (full);
}

class Win32Host final : public gc::SpikeRoot::Backend
{
public:
    Win32Host()
        : card (makeLogSink (this)),
          root (*this, card, makeLogSink (this))
    {
        card.attachRoot (root);
    }

    ~Win32Host() override
    {
        cleanupPresentation();
    }

    int run (bool selftestMode, const std::string& benchMode, int benchFrames,
             int desiredLogicalW, int desiredLogicalH);

    // gc::SpikeRoot::Backend
    void present (const gc::PixelBuffer& buffer) override;
    void requestFrame() override;
    void post (std::function<void()> fn) override;
    void startTextInput() override;
    void stopTextInput() override;
    bool systemFont (bool monospace, bool bold,
                     std::vector<std::uint8_t>& bytes,
                     std::string& descriptor, int& faceIndex) override;

private:
    static std::function<void (const char*)> makeLogSink (Win32Host* self)
    {
        return [self] (const char* line) { self->log (line); };
    }

    static LRESULT CALLBACK wndProc (HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);

    LRESULT handleMessage (UINT msg, WPARAM wParam, LPARAM lParam);
    void log (const char* line) const;
    void logf (const char* fmt, ...) const;
    void applyResize (int physicalW, int physicalH, const char* reason);
    void cleanupPresentation();
    bool ensurePresentation (int width, int height);
    void handleMouseDown (LPARAM lParam);
    void handleMouseMove (LPARAM lParam);
    void handleMouseUp (LPARAM lParam);
    void handleWheel (WPARAM wParam, LPARAM lParam);
    void handleChar (WPARAM wParam);
    void handleKeyDown (WPARAM wParam);
    void handlePointer (UINT msg, WPARAM wParam);
    bool runSelftest();
    void pumpMessages();
    void resizeClientLogical (int logicalW, int logicalH);
    POINT logicalToClient (float logicalX, float logicalY) const;
    float clientToLogicalX (int physicalX) const;
    float clientToLogicalY (int physicalY) const;
    void sendClick (float logicalX, float logicalY);

    HWND hwnd = nullptr;
    HDC memDC = nullptr;
    HDC presentDc = nullptr;
    HBITMAP dib = nullptr;
    HBITMAP oldDib = nullptr;
    std::uint32_t* dibPixels = nullptr;
    int dibW = 0;
    int dibH = 0;

    SpikeCard card;
    gc::SpikeRoot root;

    float scale = 1.0f;
    int clientPhysW = 0;
    int clientPhysH = 0;
    bool compactEquivalent = false;
    const char* pendingResizeReason = "wm_size";

    bool mouseDown = false;
    float lastMouseLogicalX = 0.0f;
    float lastMouseLogicalY = 0.0f;

    wchar_t highSurrogate = 0;
};

void Win32Host::log (const char* line) const
{
    if (line == nullptr)
        return;

    std::fputs (line, stdout);
    std::fputc ('\n', stdout);
    std::fflush (stdout);
}

void Win32Host::logf (const char* fmt, ...) const
{
    if (fmt == nullptr)
        return;

    char buffer[1024];
    std::va_list args;
    va_start (args, fmt);
    const int written = std::vsnprintf (buffer, sizeof (buffer), fmt, args);
    va_end (args);
    if (written <= 0)
        return;
    buffer[sizeof (buffer) - 1] = '\0';
    log (buffer);
}

void Win32Host::cleanupPresentation()
{
    if (memDC != nullptr)
    {
        if (oldDib != nullptr)
            SelectObject (memDC, oldDib);
        DeleteDC (memDC);
        memDC = nullptr;
        oldDib = nullptr;
    }

    if (dib != nullptr)
    {
        DeleteObject (dib);
        dib = nullptr;
    }

    dibPixels = nullptr;
    dibW = 0;
    dibH = 0;
}

bool Win32Host::ensurePresentation (int width, int height)
{
    if (memDC != nullptr && dibPixels != nullptr && dibW == width && dibH == height)
        return true;

    cleanupPresentation();

    BITMAPINFO bmi {};
    bmi.bmiHeader.biSize = sizeof (BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = width;
    bmi.bmiHeader.biHeight = -height;
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    memDC = CreateCompatibleDC (nullptr);
    if (memDC == nullptr)
        return false;

    void* bits = nullptr;
    dib = CreateDIBSection (nullptr, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (dib == nullptr || bits == nullptr)
    {
        cleanupPresentation();
        return false;
    }

    dibPixels = static_cast<std::uint32_t*> (bits);
    oldDib = static_cast<HBITMAP> (SelectObject (memDC, dib));
    dibW = width;
    dibH = height;
    return true;
}

void Win32Host::present (const gc::PixelBuffer& buffer)
{
    if (buffer.pixels == nullptr || buffer.width <= 0 || buffer.height <= 0
        || buffer.dirtyW <= 0 || buffer.dirtyH <= 0)
        return;

    if (! ensurePresentation (buffer.width, buffer.height))
        return;

    for (int row = 0; row < buffer.dirtyH; ++row)
    {
        const std::uint32_t* source = buffer.pixels
                                    + static_cast<std::size_t> (buffer.dirtyY + row) * static_cast<std::size_t> (buffer.width)
                                    + static_cast<std::size_t> (buffer.dirtyX);
        std::uint32_t* destination = dibPixels
                                   + static_cast<std::size_t> (buffer.dirtyY + row) * static_cast<std::size_t> (dibW)
                                   + static_cast<std::size_t> (buffer.dirtyX);
        std::memcpy (destination, source, static_cast<std::size_t> (buffer.dirtyW) * sizeof (std::uint32_t));
    }

    bool release = false;
    HDC target = presentDc;
    if (target == nullptr)
    {
        target = GetDC (hwnd);
        release = true;
    }

    if (target != nullptr)
    {
        BitBlt (target, buffer.dirtyX, buffer.dirtyY, buffer.dirtyW, buffer.dirtyH,
                memDC, buffer.dirtyX, buffer.dirtyY, SRCCOPY);
        if (release)
            ReleaseDC (hwnd, target);
    }
}

void Win32Host::requestFrame()
{
    if (hwnd != nullptr)
        PostMessageW (hwnd, kMsgFrame, 0, 0);
}

void Win32Host::post (std::function<void()> fn)
{
    (void) fn;
    if (hwnd != nullptr)
        PostMessageW (hwnd, kMsgPoll, 0, 0);
}

void Win32Host::startTextInput()
{
    logf ("host-spike: ime show keyboard=windows");
}

void Win32Host::stopTextInput()
{
    logf ("host-spike: ime hide keyboard=windows");
}

bool Win32Host::systemFont (bool monospace, bool bold,
                            std::vector<std::uint8_t>& bytes,
                            std::string& descriptor, int& faceIndex)
{
    const wchar_t* faceName = monospace ? L"Lucida Console" : L"Verdana";
    const wchar_t* registryFace = monospace ? L"Lucida Console" : (bold ? L"Verdana Bold" : L"Verdana");
    const int weight = bold ? FW_BOLD : FW_NORMAL;

    HDC dc = CreateCompatibleDC (nullptr);
    if (dc == nullptr)
        return false;

    HFONT font = CreateFontW (-20, 0, 0, 0, weight, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                              OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, DEFAULT_QUALITY,
                              DEFAULT_PITCH | FF_DONTCARE, faceName);
    if (font == nullptr)
    {
        DeleteDC (dc);
        return false;
    }

    HGDIOBJ oldFont = SelectObject (dc, font);
    const DWORD size = GetFontData (dc, 0, 0, nullptr, 0);
    bool ok = false;
    if (size != GDI_ERROR && size > 0)
    {
        bytes.resize (static_cast<std::size_t> (size));
        const DWORD read = GetFontData (dc, 0, 0, bytes.data(), size);
        if (read == size)
            ok = true;
        else
            bytes.clear();
    }

    SelectObject (dc, oldFont);
    DeleteObject (font);
    DeleteDC (dc);

    if (! ok)
        return false;

    descriptor = resolveFontFile (registryFace);
    if (descriptor.empty())
        descriptor = std::string ("gdi:") + wideToUtf8 (faceName);
    faceIndex = 0;

    const char* label = monospace ? "mono" : (bold ? "sans-bold" : "sans");
    logf ("host-spike: font face=%s source=%s bytes=%d faceIndex=%d",
          label, descriptor.c_str(), static_cast<int> (bytes.size()), faceIndex);
    return true;
}

POINT Win32Host::logicalToClient (float logicalX, float logicalY) const
{
    POINT point {};
    point.x = static_cast<LONG> (std::lround (static_cast<double> (logicalX) * scale));
    point.y = static_cast<LONG> (std::lround (static_cast<double> (logicalY) * scale));
    return point;
}

float Win32Host::clientToLogicalX (int physicalX) const
{
    return static_cast<float> (physicalX) / scale;
}

float Win32Host::clientToLogicalY (int physicalY) const
{
    return static_cast<float> (physicalY) / scale;
}

void Win32Host::applyResize (int physicalW, int physicalH, const char* reason)
{
    if (physicalW <= 0 || physicalH <= 0)
        return;

    const UINT dpi = hwnd != nullptr ? GetDpiForWindow (hwnd) : 96u;
    if (dpi > 0)
        scale = static_cast<float> (dpi) / 96.0f;

    clientPhysW = physicalW;
    clientPhysH = physicalH;

    root.onScaleFactorChanged (scale);
    root.onResize (physicalW, physicalH);
    compactEquivalent = root.logicalWidth() < kCompactThreshold;

    logf ("host-spike: resize w=%d h=%d scale=%.3f dpi=%u reason=%s compactEquivalent=%d threshold=%d",
          root.logicalWidth(), root.logicalHeight(), scale, dpi, reason,
          compactEquivalent ? 1 : 0, kCompactThreshold);
}

void Win32Host::handleMouseDown (LPARAM lParam)
{
    SetCapture (hwnd);
    mouseDown = true;
    const float x = clientToLogicalX (GET_X_LPARAM (lParam));
    const float y = clientToLogicalY (GET_Y_LPARAM (lParam));
    lastMouseLogicalX = x;
    lastMouseLogicalY = y;
    logf ("host-spike: dispatch op=down pointer=0 dispatchLagMs=0");
    root.onPointerDown (0, x, y, wallMsNow());
}

void Win32Host::handleMouseMove (LPARAM lParam)
{
    const float x = clientToLogicalX (GET_X_LPARAM (lParam));
    const float y = clientToLogicalY (GET_Y_LPARAM (lParam));
    lastMouseLogicalX = x;
    lastMouseLogicalY = y;
    if (mouseDown)
        root.onPointerMove (0, x, y, wallMsNow());
}

void Win32Host::handleMouseUp (LPARAM lParam)
{
    const float x = clientToLogicalX (GET_X_LPARAM (lParam));
    const float y = clientToLogicalY (GET_Y_LPARAM (lParam));
    lastMouseLogicalX = x;
    lastMouseLogicalY = y;
    if (! mouseDown)
        return;

    mouseDown = false;
    logf ("host-spike: dispatch op=up pointer=0 dispatchLagMs=0");
    root.onPointerUp (0, x, y, wallMsNow());
    if (GetCapture() == hwnd)
        ReleaseCapture();
}

void Win32Host::handleWheel (WPARAM wParam, LPARAM lParam)
{
    POINT point { GET_X_LPARAM (lParam), GET_Y_LPARAM (lParam) };
    ScreenToClient (hwnd, &point);
    const short delta = GET_WHEEL_DELTA_WPARAM (wParam);
    const float x = clientToLogicalX (point.x);
    const float y = clientToLogicalY (point.y);
    root.onWheel (x, y, 0.0f, -static_cast<float> (delta) / 120.0f);
}

void Win32Host::handleChar (WPARAM wParam)
{
    const std::uint32_t unit = static_cast<std::uint32_t> (wParam);
    if (unit < 0x20u || unit == 0x7Fu)
        return;

    std::uint32_t codepoint = 0;
    if (unit >= 0xD800u && unit <= 0xDBFFu)
    {
        highSurrogate = static_cast<wchar_t> (unit);
        return;
    }

    if (unit >= 0xDC00u && unit <= 0xDFFFu)
    {
        if (highSurrogate == 0)
            return;
        const std::uint32_t high = static_cast<std::uint32_t> (highSurrogate);
        highSurrogate = 0;
        codepoint = 0x10000u + ((high - 0xD800u) << 10) + (unit - 0xDC00u);
    }
    else
    {
        highSurrogate = 0;
        codepoint = unit;
    }

    char utf8[5] = {};
    int length = 0;
    if (codepoint < 0x80u)
    {
        utf8[0] = static_cast<char> (codepoint);
        length = 1;
    }
    else if (codepoint < 0x800u)
    {
        utf8[0] = static_cast<char> (0xC0u | (codepoint >> 6));
        utf8[1] = static_cast<char> (0x80u | (codepoint & 0x3Fu));
        length = 2;
    }
    else if (codepoint < 0x10000u)
    {
        utf8[0] = static_cast<char> (0xE0u | (codepoint >> 12));
        utf8[1] = static_cast<char> (0x80u | ((codepoint >> 6) & 0x3Fu));
        utf8[2] = static_cast<char> (0x80u | (codepoint & 0x3Fu));
        length = 3;
    }
    else
    {
        utf8[0] = static_cast<char> (0xF0u | (codepoint >> 18));
        utf8[1] = static_cast<char> (0x80u | ((codepoint >> 12) & 0x3Fu));
        utf8[2] = static_cast<char> (0x80u | ((codepoint >> 6) & 0x3Fu));
        utf8[3] = static_cast<char> (0x80u | (codepoint & 0x3Fu));
        length = 4;
    }

    utf8[length] = '\0';
    root.onTextInput (utf8);
}

void Win32Host::handleKeyDown (WPARAM wParam)
{
    gc::Key key = gc::Key::tab;
    bool handled = true;
    switch (wParam)
    {
        case VK_BACK: key = gc::Key::backspace; break;
        case VK_DELETE: key = gc::Key::del; break;
        case VK_LEFT: key = gc::Key::left; break;
        case VK_RIGHT: key = gc::Key::right; break;
        case VK_HOME: key = gc::Key::home; break;
        case VK_END: key = gc::Key::end; break;
        case VK_RETURN: key = gc::Key::enter; break;
        case VK_ESCAPE: key = gc::Key::escape; break;
        case VK_TAB: key = gc::Key::tab; break;
        default: handled = false; break;
    }

    if (handled)
        root.onKey (key);
}

void Win32Host::handlePointer (UINT msg, WPARAM wParam)
{
    const UINT32 pointerId = static_cast<UINT32> (LOWORD (wParam));
    POINTER_INFO info {};
    if (! GetPointerInfo (pointerId, &info))
        return;

    POINT point = info.ptPixelLocation;
    ScreenToClient (hwnd, &point);
    const int id = static_cast<int> (info.pointerId) + 1;
    const float x = clientToLogicalX (point.x);
    const float y = clientToLogicalY (point.y);

    if (msg == WM_POINTERDOWN)
    {
        logf ("host-spike: dispatch op=down pointer=%d dispatchLagMs=0", id);
        root.onPointerDown (id, x, y, wallMsNow());
    }
    else if (msg == WM_POINTERUPDATE)
    {
        root.onPointerMove (id, x, y, wallMsNow());
    }
    else if (msg == WM_POINTERUP || msg == WM_POINTERCAPTURECHANGED)
    {
        logf ("host-spike: dispatch op=up pointer=%d dispatchLagMs=0", id);
        root.onPointerUp (id, x, y, wallMsNow());
    }
}

LRESULT CALLBACK Win32Host::wndProc (HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    Win32Host* self = nullptr;
    if (msg == WM_NCCREATE)
    {
        auto* create = reinterpret_cast<CREATESTRUCTW*> (lParam);
        self = static_cast<Win32Host*> (create->lpCreateParams);
        SetWindowLongPtrW (hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR> (self));
        self->hwnd = hwnd;
    }
    else
    {
        self = reinterpret_cast<Win32Host*> (GetWindowLongPtrW (hwnd, GWLP_USERDATA));
    }

    if (self != nullptr)
        return self->handleMessage (msg, wParam, lParam);

    return DefWindowProcW (hwnd, msg, wParam, lParam);
}

LRESULT Win32Host::handleMessage (UINT msg, WPARAM wParam, LPARAM lParam)
{
    switch (msg)
    {
        case WM_ERASEBKGND:
            return 1;

        case WM_PAINT:
        {
            PAINTSTRUCT ps {};
            HDC paintDc = BeginPaint (hwnd, &ps);
            presentDc = paintDc;
            root.onFrame();
            presentDc = nullptr;
            EndPaint (hwnd, &ps);
            return 0;
        }

        case kMsgFrame:
            root.onFrame();
            return 0;

        case kMsgPoll:
            root.onPoll();
            return 0;

        case WM_SIZE:
        {
            if (wParam == SIZE_MINIMIZED)
                return 0;
            const int width = LOWORD (lParam);
            const int height = HIWORD (lParam);
            applyResize (width, height, pendingResizeReason);
            pendingResizeReason = "wm_size";
            InvalidateRect (hwnd, nullptr, FALSE);
            return 0;
        }

        case WM_DPICHANGED:
        {
            const float newScale = static_cast<float> (HIWORD (wParam)) / 96.0f;
            root.onScaleFactorChanged (newScale);
            pendingResizeReason = "dpi";
            const auto* suggested = reinterpret_cast<const RECT*> (lParam);
            SetWindowPos (hwnd, nullptr, suggested->left, suggested->top,
                          suggested->right - suggested->left, suggested->bottom - suggested->top,
                          SWP_NOZORDER | SWP_NOACTIVATE);
            return 0;
        }

        case WM_LBUTTONDOWN:
            handleMouseDown (lParam);
            return 0;

        case WM_MOUSEMOVE:
            handleMouseMove (lParam);
            return 0;

        case WM_LBUTTONUP:
            handleMouseUp (lParam);
            return 0;

        case WM_CAPTURECHANGED:
            if (mouseDown)
            {
                mouseDown = false;
                root.onPointerUp (0, lastMouseLogicalX, lastMouseLogicalY, wallMsNow());
            }
            return 0;

        case WM_MOUSEWHEEL:
            handleWheel (wParam, lParam);
            return 0;

        case WM_CHAR:
            handleChar (wParam);
            return 0;

        case WM_KEYDOWN:
            handleKeyDown (wParam);
            if (wParam == VK_BACK || wParam == VK_DELETE || wParam == VK_LEFT || wParam == VK_RIGHT
                || wParam == VK_HOME || wParam == VK_END || wParam == VK_RETURN || wParam == VK_ESCAPE
                || wParam == VK_TAB)
                return 0;
            break;

        case WM_POINTERDOWN:
        case WM_POINTERUPDATE:
        case WM_POINTERUP:
        case WM_POINTERCAPTURECHANGED:
            handlePointer (msg, wParam);
            return 0;

        case WM_CLOSE:
            DestroyWindow (hwnd);
            return 0;

        case WM_DESTROY:
            PostQuitMessage (0);
            return 0;

        default:
            break;
    }

    return DefWindowProcW (hwnd, msg, wParam, lParam);
}

void Win32Host::pumpMessages()
{
    MSG msg {};
    while (PeekMessageW (&msg, nullptr, 0, 0, PM_REMOVE) > 0)
    {
        TranslateMessage (&msg);
        DispatchMessageW (&msg);
    }
}

void Win32Host::sendClick (float logicalX, float logicalY)
{
    const POINT point = logicalToClient (logicalX, logicalY);
    const LPARAM lParam = MAKELPARAM (point.x, point.y);
    SendMessageW (hwnd, WM_LBUTTONDOWN, MK_LBUTTON, lParam);
    SendMessageW (hwnd, WM_LBUTTONUP, 0, lParam);
    pumpMessages();
}

void Win32Host::resizeClientLogical (int logicalW, int logicalH)
{
    const int physicalW = static_cast<int> (std::lround (static_cast<double> (logicalW) * scale));
    const int physicalH = static_cast<int> (std::lround (static_cast<double> (logicalH) * scale));

    RECT windowRect {};
    RECT clientRect {};
    GetWindowRect (hwnd, &windowRect);
    GetClientRect (hwnd, &clientRect);
    const int frameW = (windowRect.right - windowRect.left) - clientRect.right;
    const int frameH = (windowRect.bottom - windowRect.top) - clientRect.bottom;

    SetWindowPos (hwnd, nullptr, 0, 0, physicalW + frameW, physicalH + frameH,
                  SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    pumpMessages();
}

bool Win32Host::runSelftest()
{
    int passed = 0;
    int failed = 0;
    auto report = [this, &passed, &failed] (const char* name, bool ok)
    {
        logf ("host-spike: selftest %s %s", name, ok ? "pass" : "fail");
        if (ok)
            ++passed;
        else
            ++failed;
    };

    pumpMessages();
    const gc::SpikeLayout layout = gc::SpikeCard::computeLayout (root.logicalWidth(), root.logicalHeight());

    // Tap cell.
    sendClick (layout.tap.x + layout.tap.w * 0.5f, layout.tap.y + layout.tap.h * 0.5f);
    sendClick (layout.tap.x + layout.tap.w * 0.5f, layout.tap.y + layout.tap.h * 0.5f);
    report ("tap-cell", card.tapCount() == 2);

    // Drag out of its box and release outside.
    {
        const POINT start = logicalToClient (layout.drag.x + layout.drag.w * 0.5f,
                                             layout.drag.y + layout.drag.h * 0.5f);
        const POINT finish = logicalToClient (layout.drag.x + layout.drag.w + 60.0f,
                                              layout.drag.y + layout.drag.h * 0.5f);
        SendMessageW (hwnd, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM (start.x, start.y));
        SendMessageW (hwnd, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM (finish.x, finish.y));
        SendMessageW (hwnd, WM_LBUTTONUP, 0, MAKELPARAM (finish.x, finish.y));
        pumpMessages();
        report ("drag-outside", card.dragContinuedOutside() && card.releasedOutside());
    }

    // Keyboard text entry and backspace.
    {
        sendClick (layout.field.x + layout.field.w * 0.5f, layout.field.y + layout.field.h * 0.5f);
        SendMessageW (hwnd, WM_CHAR, static_cast<WPARAM> ('G'), 0);
        SendMessageW (hwnd, WM_CHAR, static_cast<WPARAM> ('r'), 0);
        SendMessageW (hwnd, WM_CHAR, static_cast<WPARAM> ('i'), 0);
        SendMessageW (hwnd, WM_CHAR, static_cast<WPARAM> ('d'), 0);
        SendMessageW (hwnd, WM_KEYDOWN, VK_BACK, 0);
        pumpMessages();
        report ("keyboard", card.isFieldFocused() && card.fieldContents() == "Gri");
    }

    // Vertical scrollbar drag.
    {
        const float before = card.scrollPosition();
        const POINT start = logicalToClient (layout.scrollTrack.x + layout.scrollTrack.w * 0.5f,
                                             layout.scrollPanel.y + 30.0f);
        const POINT finish = logicalToClient (layout.scrollTrack.x + layout.scrollTrack.w * 0.5f,
                                              layout.scrollPanel.y + 90.0f);
        SendMessageW (hwnd, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM (start.x, start.y));
        SendMessageW (hwnd, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM (finish.x, finish.y));
        SendMessageW (hwnd, WM_LBUTTONUP, 0, MAKELPARAM (finish.x, finish.y));
        pumpMessages();
        report ("scrollbar", card.scrollPosition() > before);
    }

    // Wheel over the scroll panel.
    {
        const float before = card.scrollPosition();
        const POINT clientPoint = logicalToClient (layout.scrollPanel.x + 20.0f, layout.scrollPanel.y + 20.0f);
        POINT screenPoint = clientPoint;
        ClientToScreen (hwnd, &screenPoint);
        SendMessageW (hwnd, WM_MOUSEWHEEL, MAKEWPARAM (0, -WHEEL_DELTA),
                      MAKELPARAM (screenPoint.x, screenPoint.y));
        pumpMessages();
        report ("wheel", card.scrollPosition() > before);
    }

    // Resize below and above the compact threshold.
    {
        resizeClientLogical (1000, 700);
        const bool compact = root.logicalWidth() == 1000 && root.logicalHeight() == 700 && compactEquivalent;
        resizeClientLogical (1180, 900);
        const bool expanded = root.logicalWidth() == 1180 && root.logicalHeight() == 900 && ! compactEquivalent;
        report ("resize-compact", compact && expanded);
    }

    logf ("host-spike: selftest summary pass=%d fail=%d", passed, failed);
    return failed == 0;
}

int Win32Host::run (bool selftestMode, const std::string& benchMode, int benchFrames,
                    int desiredLogicalW, int desiredLogicalH)
{
    SetProcessDpiAwarenessContext (DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

    WNDCLASSEXW windowClass {};
    windowClass.cbSize = sizeof (WNDCLASSEXW);
    windowClass.style = CS_HREDRAW | CS_VREDRAW;
    windowClass.lpfnWndProc = &Win32Host::wndProc;
    windowClass.hInstance = GetModuleHandleW (nullptr);
    windowClass.lpszClassName = L"GridControllerHostSpike";
    windowClass.hCursor = LoadCursorW (nullptr, MAKEINTRESOURCEW (32512));

    if (RegisterClassExW (&windowClass) == 0 && GetLastError() != ERROR_CLASS_ALREADY_EXISTS)
        return 1;

    const UINT initialDpi = std::max<UINT> (96u, GetDpiForSystem());
    if (initialDpi > 0)
        scale = static_cast<float> (initialDpi) / 96.0f;
    const int initialW = static_cast<int> (std::lround (static_cast<double> (desiredLogicalW) * scale));
    const int initialH = static_cast<int> (std::lround (static_cast<double> (desiredLogicalH) * scale));

    RECT windowRect { 0, 0, initialW, initialH };
    AdjustWindowRectExForDpi (&windowRect, WS_OVERLAPPEDWINDOW, FALSE, 0, initialDpi);

    hwnd = CreateWindowExW (0, windowClass.lpszClassName, L"Grid Controller - host spike",
                            WS_OVERLAPPEDWINDOW | WS_VISIBLE, CW_USEDEFAULT, CW_USEDEFAULT,
                            windowRect.right - windowRect.left, windowRect.bottom - windowRect.top,
                            nullptr, nullptr, windowClass.hInstance, this);
    if (hwnd == nullptr)
        return 1;

    ShowWindow (hwnd, SW_SHOW);
    UpdateWindow (hwnd);
    pumpMessages();

    logf ("host-spike: build=%s platform=win32 root=%dx%d scale=%.3f",
          #ifdef NDEBUG
          "release",
          #else
          "debug",
          #endif
          clientPhysW, clientPhysH, scale);

    if (selftestMode)
    {
        const bool ok = runSelftest();
        DestroyWindow (hwnd);
        hwnd = nullptr;
        return ok ? 0 : 1;
    }

    if (! benchMode.empty())
    {
        root.runBench (benchMode, benchFrames, [this]
        {
            PostQuitMessage (0);
        });
    }

    MSG msg {};
    while (GetMessageW (&msg, nullptr, 0, 0) > 0)
    {
        TranslateMessage (&msg);
        DispatchMessageW (&msg);
    }

    hwnd = nullptr;
    return 0;
}
} // namespace

int runHostSpike (int argc, char** argv)
{
    bool selftest = false;
    std::string benchMode;
    int benchFrames = 240;
    int logicalW = 1180;
    int logicalH = 900;

    for (int i = 1; i < argc; ++i)
    {
        const std::string arg = argv[i] != nullptr ? argv[i] : "";
        if (arg == "--selftest")
        {
            selftest = true;
        }
        else if (arg == "--bench" && i + 1 < argc)
        {
            benchMode = argv[++i] != nullptr ? argv[i] : "";
        }
        else if (arg == "--frames" && i + 1 < argc)
        {
            benchFrames = std::max (1, std::atoi (argv[++i]));
        }
        else if (arg == "--size" && i + 1 < argc)
        {
            const char* value = argv[++i] != nullptr ? argv[i] : "";
            char* end = nullptr;
            const long w = std::strtol (value, &end, 10);
            const long h = (end != nullptr && (*end == 'x' || *end == 'X'))
                               ? std::strtol (end + 1, nullptr, 10) : 0;
            if (w > 0 && h > 0)
            {
                logicalW = static_cast<int> (w);
                logicalH = static_cast<int> (h);
            }
        }
    }

    Win32Host host;
    return host.run (selftest, benchMode, benchFrames, logicalW, logicalH);
}
} // namespace gc::shell::windows

// Story 48 (Epic 3 P4, D48-a): the production Win32 host (see header).
// Converted in place from the story-41 spike card host: the same DIB
// presentation, pointer/keyboard plumbing and GDI font loading, now generic
// over the gc::Component root, owning the message loop and the window
// lifecycle, and driven through gc::Root's Backend interface.

#include "Win32Host.h"

#include "Win32Keyboard.h"

#include <windowsx.h>

#include "base/Math.h"
#include "base/String.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace gc::shell::windows
{
namespace
{
constexpr UINT kMsgFrame = WM_APP + 41;
constexpr UINT kMsgPoll = WM_APP + 42;
constexpr UINT_PTR kTimerPoll = 1;
constexpr UINT kPollTimerMs = 8;
constexpr wchar_t kWindowClass[] = L"GridControllerWindow";
constexpr wchar_t kWindowTitle[] = L"Grid Controller";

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
} // namespace

Win32Host::Win32Host (std::unique_ptr<gc::Component> rootComponent, Options options)
    : componentOwner (std::move (rootComponent)),
      logSink (std::move (options.logSink))
{
    SetProcessDpiAwarenessContext (DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

    const UINT initialDpi = std::max<UINT> (96u, GetDpiForSystem());
    scale = static_cast<float> (initialDpi) / 96.0f;

    gc::Root::Options rootOptions;
    rootOptions.initialScale = scale;
    rootOptions.logSink = logSink;
    rootPtr = std::make_unique<gc::Root> (static_cast<gc::Root::Backend&> (*this), *componentOwner, rootOptions);

    WNDCLASSEXW windowClass {};
    windowClass.cbSize = sizeof (WNDCLASSEXW);
    windowClass.style = CS_HREDRAW | CS_VREDRAW;
    windowClass.lpfnWndProc = &Win32Host::wndProc;
    windowClass.hInstance = GetModuleHandleW (nullptr);
    windowClass.lpszClassName = kWindowClass;
    windowClass.hCursor = LoadCursorW (nullptr, MAKEINTRESOURCEW (32512));

    if (RegisterClassExW (&windowClass) == 0 && GetLastError() != ERROR_CLASS_ALREADY_EXISTS)
        return;

    const int physicalW = static_cast<int> (std::lround (static_cast<double> (options.logicalWidth) * scale));
    const int physicalH = static_cast<int> (std::lround (static_cast<double> (options.logicalHeight) * scale));

    RECT windowRect { 0, 0, physicalW, physicalH };
    AdjustWindowRectExForDpi (&windowRect, WS_OVERLAPPEDWINDOW, FALSE, 0, initialDpi);
    const int windowW = windowRect.right - windowRect.left;
    const int windowH = windowRect.bottom - windowRect.top;

    RECT workArea {};
    SystemParametersInfoW (SPI_GETWORKAREA, 0, &workArea, 0);
    const int x = workArea.left + ((workArea.right - workArea.left) - windowW) / 2;
    const int y = workArea.top + ((workArea.bottom - workArea.top) - windowH) / 2;

    const DWORD style = WS_OVERLAPPEDWINDOW | (options.showWindow ? WS_VISIBLE : 0);
    hwnd = CreateWindowExW (0, kWindowClass, kWindowTitle, style, x, y, windowW, windowH,
                            nullptr, nullptr, windowClass.hInstance, this);
    if (hwnd == nullptr)
        return;

    SetTimer (hwnd, kTimerPoll, kPollTimerMs, nullptr);

    RECT client {};
    if (GetClientRect (hwnd, &client))
        applyResize (client.right - client.left, client.bottom - client.top, "create");
    if (options.showWindow)
    {
        ShowWindow (hwnd, SW_SHOW);
        UpdateWindow (hwnd);
    }
}

Win32Host::~Win32Host()
{
    if (hwnd != nullptr)
    {
        KillTimer (hwnd, kTimerPoll);
        DestroyWindow (hwnd);
        hwnd = nullptr;
        // The destroy posted WM_QUIT (the loop's exit signal); drop it so the
        // next host on this thread is not immediately told to quit.
        MSG message {};
        while (PeekMessageW (&message, nullptr, WM_QUIT, WM_QUIT, PM_REMOVE) > 0)
        {
        }
    }
    cleanupPresentation();
    rootPtr.reset();
    componentOwner.reset();
}

void Win32Host::log (const char* line) const
{
    if (line == nullptr)
        return;
    if (logSink)
    {
        logSink (line);
        return;
    }
    std::fputs (line, stdout);
    std::fputc ('\n', stdout);
    std::fflush (stdout);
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

    rootPtr->onScaleFactorChanged (scale);
    rootPtr->onResize (physicalW, physicalH);
    pendingResizeReason = "wm_size";
    gc::ignoreUnused (reason);
}

//==============================================================================
// gc::Root::Backend
//==============================================================================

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
    (void) fn;   // Root::post already queued the work; this only wakes the loop
    if (hwnd != nullptr)
        PostMessageW (hwnd, kMsgPoll, 0, 0);
}

void Win32Host::startTextInput()
{
    // Text entry is focus-based (Root's focused TextEditor); the OS IME is
    // left to DefWindowProc.
}

void Win32Host::stopTextInput()
{
}

bool Win32Host::systemFont (bool monospace, bool bold,
                            std::vector<std::uint8_t>& bytes,
                            std::string& descriptor, int& faceIndex)
{
    bytes.clear();
    descriptor.clear();
    faceIndex = 0;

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
    return true;
}

//==============================================================================
// Input
//==============================================================================

void Win32Host::handleMouseDown (LPARAM lParam)
{
    SetCapture (hwnd);
    mouseDown = true;
    const float x = clientToLogicalX (GET_X_LPARAM (lParam));
    const float y = clientToLogicalY (GET_Y_LPARAM (lParam));
    lastMouseLogicalX = x;
    lastMouseLogicalY = y;
    rootPtr->onPointerDown (0, x, y, wallMsNow());
}

void Win32Host::handleMouseMove (LPARAM lParam)
{
    const float x = clientToLogicalX (GET_X_LPARAM (lParam));
    const float y = clientToLogicalY (GET_Y_LPARAM (lParam));
    lastMouseLogicalX = x;
    lastMouseLogicalY = y;
    if (mouseDown)
        rootPtr->onPointerMove (0, x, y, wallMsNow());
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
    rootPtr->onPointerUp (0, x, y, wallMsNow());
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
    // The toolkit convention: a positive wheel delta scrolls up (away from the
    // user), which is a positive deltaY for Root.
    rootPtr->onWheel (x, y, 0.0f, static_cast<float> (delta) / 120.0f);
}

void Win32Host::handleChar (WPARAM wParam)
{
    const gc::String text = utf16UnitToText (static_cast<std::uint32_t> (wParam), highSurrogate);
    if (text.isNotEmpty())
        rootPtr->onTextInput (text.toRawUTF8());
}

void Win32Host::handleKeyDown (WPARAM wParam)
{
    gc::Key key = gc::Key::tab;
    if (navigationKeyFor (static_cast<std::uint32_t> (wParam), key))
        rootPtr->onKey (key);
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
        rootPtr->onPointerDown (id, x, y, wallMsNow());
    else if (msg == WM_POINTERUPDATE)
        rootPtr->onPointerMove (id, x, y, wallMsNow());
    else if (msg == WM_POINTERUP || msg == WM_POINTERCAPTURECHANGED)
        rootPtr->onPointerUp (id, x, y, wallMsNow());
}

//==============================================================================
// Window procedure
//==============================================================================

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
            const HDC paintDc = BeginPaint (hwnd, &ps);
            presentDc = paintDc;
            rootPtr->onFrame();
            // Restore whatever Root did not repaint (uncovered regions).
            if (memDC != nullptr && dibPixels != nullptr)
            {
                RECT client {};
                if (GetClientRect (hwnd, &client))
                    BitBlt (paintDc, 0, 0, client.right - client.left, client.bottom - client.top,
                            memDC, 0, 0, SRCCOPY);
            }
            presentDc = nullptr;
            EndPaint (hwnd, &ps);
            return 0;
        }

        case kMsgFrame:
            rootPtr->onFrame();
            return 0;

        case kMsgPoll:
            rootPtr->onPoll();
            return 0;

        case WM_TIMER:
            if (wParam == kTimerPoll)
            {
                rootPtr->onPoll();
                return 0;
            }
            break;

        case WM_SIZE:
        {
            if (wParam == SIZE_MINIMIZED)
                return 0;
            const int width = LOWORD (lParam);
            const int height = HIWORD (lParam);
            applyResize (width, height, pendingResizeReason);
            InvalidateRect (hwnd, nullptr, FALSE);
            return 0;
        }

        case WM_DPICHANGED:
        {
            const auto* suggested = reinterpret_cast<const RECT*> (lParam);
            pendingResizeReason = "dpi";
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
                rootPtr->onPointerUp (0, lastMouseLogicalX, lastMouseLogicalY, wallMsNow());
            }
            return 0;

        case WM_MOUSEWHEEL:
            handleWheel (wParam, lParam);
            return 0;

        case WM_CHAR:
            handleChar (wParam);
            return 0;

        case WM_KEYDOWN:
        {
            gc::Key key = gc::Key::tab;
            if (navigationKeyFor (static_cast<std::uint32_t> (wParam), key))
            {
                rootPtr->onKey (key);
                return 0;
            }
            break;
        }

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
            KillTimer (hwnd, kTimerPoll);
            PostQuitMessage (0);
            return 0;

        case WM_NCDESTROY:
            SetWindowLongPtrW (hwnd, GWLP_USERDATA, 0);
            hwnd = nullptr;
            break;

        default:
            break;
    }

    return DefWindowProcW (hwnd, msg, wParam, lParam);
}

int Win32Host::run()
{
    MSG message {};
    while (GetMessageW (&message, nullptr, 0, 0) > 0)
    {
        TranslateMessage (&message);
        DispatchMessageW (&message);
    }
    return 0;
}

void Win32Host::requestClose()
{
    if (hwnd != nullptr)
        PostMessageW (hwnd, WM_CLOSE, 0, 0);
}

void Win32Host::pumpForTests()
{
    MSG message {};
    while (PeekMessageW (&message, nullptr, 0, 0, PM_REMOVE) > 0)
    {
        TranslateMessage (&message);
        DispatchMessageW (&message);
    }
    if (rootPtr != nullptr)
        rootPtr->onPoll();
}

std::uint32_t Win32Host::pixelForTests (int physicalX, int physicalY) const
{
    if (dibPixels == nullptr || physicalX < 0 || physicalY < 0 || physicalX >= dibW || physicalY >= dibH)
        return 0;
    return dibPixels[static_cast<std::size_t> (physicalY) * static_cast<std::size_t> (dibW)
                     + static_cast<std::size_t> (physicalX)];
}
} // namespace gc::shell::windows

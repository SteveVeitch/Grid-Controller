// Story 48 (Epic 3 P4, D48-a): the Windows production host. Owns the native
// window (per-monitor-DPI aware, title bar "Grid Controller", centred at
// 1180 x 900 logical, resizable), a gc::Root over the shared component tree,
// the Win32 message loop and the GDI presentation (a DIB section bit-blitted
// into the paint DC). The window hosts any gc::Component root; the Windows
// shell passes the shared MainView.
//
// Input: mouse and WM_POINTER touch/pen as Root pointer streams, WM_CHAR text
// through Win32Keyboard (UTF-16 pairs joined), the nine navigation keys as
// Root::onKey, the wheel with the toolkit's sign (positive = away from the
// user). Timers and posted work run on the UI thread only: Root::post and
// requestFrame post kMsgPoll / kMsgFrame, and an 8 ms WM_TIMER drives
// Root::onPoll so gc::Timer callbacks fire without an explicit frame.
#pragma once

#ifndef NOMINMAX
    #define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
    #define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include "ui/fw/Component.h"
#include "ui/fw/Root.h"

#include <cstdint>
#include <functional>
#include <memory>

namespace gc::shell::windows
{
class Win32Host final : private gc::Root::Backend
{
public:
    struct Options
    {
        int logicalWidth = 1180;
        int logicalHeight = 900;
        std::function<void (const char*)> logSink;
        bool showWindow = true;   // tests create a hidden host
    };

    explicit Win32Host (std::unique_ptr<gc::Component> rootComponent, Options options = {});
    ~Win32Host() override;

    GC_DECLARE_NON_COPYABLE (Win32Host)

    [[nodiscard]] gc::Root& root() noexcept { return *rootPtr; }
    [[nodiscard]] gc::Component& component() noexcept { return *componentOwner; }
    [[nodiscard]] HWND windowHandle() const noexcept { return hwnd; }

    // The message loop (GetMessage / TranslateMessage / DispatchMessage until
    // WM_QUIT; WM_CLOSE destroys the window and posts WM_QUIT).
    int run();
    void requestClose();

    // Test seams: dispatch all pending messages and run due timers, and read
    // back the presented DIB pixel at physical client coordinates.
    void pumpForTests();
    [[nodiscard]] std::uint32_t pixelForTests (int physicalX, int physicalY) const;

private:
    // gc::Root::Backend
    void present (const gc::PixelBuffer& buffer) override;
    void requestFrame() override;
    void post (std::function<void()> fn) override;
    void startTextInput() override;
    void stopTextInput() override;
    bool systemFont (bool monospace, bool bold,
                     std::vector<std::uint8_t>& bytes,
                     std::string& descriptor, int& faceIndex) override;

    static LRESULT CALLBACK wndProc (HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    LRESULT handleMessage (UINT msg, WPARAM wParam, LPARAM lParam);

    void log (const char* line) const;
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
    void paintNow();
    float clientToLogicalX (int physicalX) const;
    float clientToLogicalY (int physicalY) const;

    std::unique_ptr<gc::Component> componentOwner;
    std::unique_ptr<gc::Root> rootPtr;
    std::function<void (const char*)> logSink;

    HWND hwnd = nullptr;
    HDC memDC = nullptr;
    HDC presentDc = nullptr;
    HBITMAP dib = nullptr;
    HBITMAP oldDib = nullptr;
    std::uint32_t* dibPixels = nullptr;
    int dibW = 0;
    int dibH = 0;

    float scale = 1.0f;
    int clientPhysW = 0;
    int clientPhysH = 0;
    const char* pendingResizeReason = "wm_size";

    bool mouseDown = false;
    float lastMouseLogicalX = 0.0f;
    float lastMouseLogicalY = 0.0f;

    std::uint32_t highSurrogate = 0;
};
} // namespace gc::shell::windows

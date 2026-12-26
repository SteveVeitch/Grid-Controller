// Story 48 (Epic 3 P4, D48-a/D48-e): headless tests for the Windows shell's
// own Win32 host and keyboard mapping. No toolkit, no audio device: a hidden
// Win32Host is pumped explicitly on the test thread. The doctest main lives in
// PadGridTests.cpp; this is a case-only TU of gc_ui_tests.
#include <doctest/doctest.h>

#if defined(_WIN32)

#include "Win32Host.h"
#include "Win32Keyboard.h"

#include "ui/fw/Component.h"
#include "ui/fw/Graphics.h"
#include "ui/fw/Timer.h"
#include "base/String.h"

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <memory>
#include <thread>

namespace
{
struct KeyCase { std::uint32_t vk; gc::Key key; };

// A counting root component that paints one exact-colour rectangle.
struct PaintCountingComponent final : public gc::Component
{
    int paints = 0;
    std::uint32_t colour = 0xFF336699u;
    gc::Rect<int> paintRect { 10, 20, 50, 40 };

    void paint (gc::Graphics& g) override
    {
        ++paints;
        g.fillAll (gc::Colour (0xFF000000u));
        g.setColour (gc::Colour (colour));
        g.fillRect (paintRect);
    }
};

struct CountingTimer final : public gc::Timer
{
    int fires = 0;
    void timerCallback() override { ++fires; }
};

gc::shell::windows::Win32Host::Options hiddenHostOptions()
{
    gc::shell::windows::Win32Host::Options options;
    options.logicalWidth = 400;
    options.logicalHeight = 300;
    options.showWindow = false;
    options.logSink = [] (const char*) {};
    return options;
}
} // namespace

TEST_SUITE ("story 48 win32 shell")
{
TEST_CASE ("utf16UnitToText joins surrogate pairs, drops lone surrogates and drops control characters")
{
    std::uint32_t pendingHighSurrogate = 0;
    namespace kb = gc::shell::windows;

    CHECK (kb::utf16UnitToText (0xD83Du, pendingHighSurrogate).isEmpty());
    CHECK (pendingHighSurrogate == 0xD83Du);
    CHECK (kb::utf16UnitToText (0xDE00u, pendingHighSurrogate)
           == gc::String ("\xF0\x9F\x98\x80", 4));   // U+1F600 (grinning face)
    CHECK (pendingHighSurrogate == 0u);

    // A lone low surrogate and a high surrogate followed by a BMP character.
    CHECK (kb::utf16UnitToText (0xDC00u, pendingHighSurrogate).isEmpty());
    CHECK (kb::utf16UnitToText (0xD83Du, pendingHighSurrogate).isEmpty());
    CHECK (kb::utf16UnitToText ('A', pendingHighSurrogate) == "A");
    CHECK (pendingHighSurrogate == 0u);

    for (const std::uint32_t control : { 0x0000u, 0x0001u, 0x001Fu, 0x007Fu })
        CHECK (kb::utf16UnitToText (control, pendingHighSurrogate).isEmpty());
    CHECK (kb::utf16UnitToText (0x0020u, pendingHighSurrogate) == " ");
    CHECK (kb::utf16UnitToText (0x00E9u, pendingHighSurrogate) == "\xC3\xA9");
}

TEST_CASE ("navigationKeyFor maps the nine navigation virtual keys and rejects ordinary keys")
{
    const KeyCase cases[] = {
        { 0x08, gc::Key::backspace }, { 0x2E, gc::Key::del },
        { 0x25, gc::Key::left },      { 0x27, gc::Key::right },
        { 0x24, gc::Key::home },      { 0x23, gc::Key::end },
        { 0x0D, gc::Key::enter },     { 0x1B, gc::Key::escape },
        { 0x09, gc::Key::tab }
    };
    for (const auto& c : cases)
    {
        gc::Key out = gc::Key::tab;
        REQUIRE (gc::shell::windows::navigationKeyFor (c.vk, out));
        CHECK (out == c.key);
    }

    gc::Key out = gc::Key::escape;
    CHECK_FALSE (gc::shell::windows::navigationKeyFor (0x41, out)); // 'A'
}

TEST_CASE ("a hidden Win32Host paints, presents, runs posted work and timers on the test thread, and resizes")
{
    auto component = std::make_unique<PaintCountingComponent>();
    auto* raw = component.get();
    gc::shell::windows::Win32Host host (std::move (component), hiddenHostOptions());
    REQUIRE (host.windowHandle() != nullptr);
    REQUIRE (host.root().logicalWidth() == 400);
    REQUIRE (host.root().logicalHeight() == 300);
    host.pumpForTests();

    const int paintsBefore = raw->paints;
    raw->repaint();
    host.pumpForTests();
    CHECK (raw->paints > paintsBefore);

    const float scale = host.root().scaleFactor();
    const int px = static_cast<int> (std::lround ((raw->paintRect.getX() + 5) * scale));
    const int py = static_cast<int> (std::lround ((raw->paintRect.getY() + 5) * scale));
    CHECK (host.pixelForTests (px, py) == raw->colour);
    CHECK (host.pixelForTests (1, 1) == 0xFF000000u);

    // Root::post queues work for the UI thread; a worker thread never runs it.
    std::atomic<bool> postedRan { false };
    std::thread worker ([&]
    {
        host.root().post ([&] { postedRan.store (true); });
    });
    worker.join();
    CHECK_FALSE (postedRan.load());
    host.pumpForTests();
    CHECK (postedRan.load());

    // A 1 ms timer fires only after a pump, never from the worker's wall clock.
    CountingTimer timer;
    timer.startTimer (1);
    std::this_thread::sleep_for (std::chrono::milliseconds (20));
    CHECK (timer.fires == 0);
    host.pumpForTests();
    CHECK (timer.fires >= 1);
    timer.stopTimer();

    // Resizing the native window updates Root's logical size.
    const int beforeW = host.root().logicalWidth();
    const int beforeH = host.root().logicalHeight();
    RECT client {};
    REQUIRE (GetClientRect (host.windowHandle(), &client) != 0);
    const int nonClientW = (client.right - client.left) - 400;
    const int nonClientH = (client.bottom - client.top) - 300;
    REQUIRE (SetWindowPos (host.windowHandle(), nullptr, 0, 0,
                           520 + nonClientW, 380 + nonClientH,
                           SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOMOVE) != 0);
    host.pumpForTests();
    REQUIRE (GetClientRect (host.windowHandle(), &client) != 0);
    const float newScale = host.root().scaleFactor();
    CHECK (host.root().logicalWidth()
           == static_cast<int> (std::lround ((client.right - client.left) / newScale)));
    CHECK (host.root().logicalHeight()
           == static_cast<int> (std::lround ((client.bottom - client.top) / newScale)));
    CHECK (host.root().logicalWidth() != beforeW);
    CHECK (host.root().logicalHeight() != beforeH);
}

TEST_CASE ("a hidden Win32Host destroys cleanly so a second host runs on the same thread")
{
    for (int i = 0; i < 2; ++i)
    {
        gc::shell::windows::Win32Host host (std::make_unique<PaintCountingComponent>(), hiddenHostOptions());
        host.pumpForTests();
        CHECK (host.root().logicalWidth() == 400);
    }
}
} // TEST_SUITE ("story 48 win32 shell")

#endif // _WIN32

// Story 47 (Epic 3 P3): the temporary toolkit window bridge (see header).
// Compiled by both shells; deleted by the second of stories 48 and 49.

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#elif defined(__ANDROID__)
#include <android/font.h>
#include <android/font_matcher.h>
#include <fstream>
#endif

#include "shells/common/JuceWindowBridge.h"

#include "ui/MainView.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <utility>

namespace gc::ui::shell
{
namespace
{
juce::String toJuceString (const gc::String& text)
{
    return juce::String::fromUTF8 (text.toRawUTF8(), text.getNumBytesAsUTF8());
}

gc::String fromJuceString (const juce::String& text)
{
    return gc::String (text.toRawUTF8(), static_cast<int> (text.getNumBytesAsUTF8()));
}

#if defined(_WIN32)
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
#elif defined(__ANDROID__)
bool readFontFile (const std::string& path, std::vector<std::uint8_t>& bytes)
{
    std::ifstream file (path, std::ios::binary);
    if (! file.is_open())
        return false;
    file.seekg (0, std::ios::end);
    const std::streamoff size = file.tellg();
    file.seekg (0, std::ios::beg);
    if (size <= 0)
        return false;
    bytes.resize (static_cast<std::size_t> (size));
    file.read (reinterpret_cast<char*> (bytes.data()), size);
    return static_cast<std::streamoff> (file.gcount()) == size;
}
#endif
} // namespace

JuceWindowBridge::JuceWindowBridge (std::unique_ptr<gc::ui::MainView> viewToOwn)
    : viewOwner (std::move (viewToOwn)),
      viewPtr (viewOwner.get())
{
    setWantsKeyboardFocus (true);
    setOpaque (true);

    gc::Root::Options options;
    options.initialScale = 1.0f;
    options.logSink = [] (const char* line)
    {
        if (line != nullptr)
            juce::Logger::writeToLog (juce::String (line));
    };
    root = std::make_unique<gc::Root> (static_cast<gc::Root::Backend&> (*this), *viewPtr, options);
    startTimer (50);
}

JuceWindowBridge::~JuceWindowBridge()
{
    stopTimer();
    root.reset();
}

void JuceWindowBridge::syncFrame()
{
    const int w = std::max (1, getWidth());
    const int h = std::max (1, getHeight());
    root->onResize (w, h);
    root->onFrame();
}

void JuceWindowBridge::forwardPinch (float localX, float localY, std::int64_t wallMs, float scaleFactor)
{
    root->onMagnify (localX, localY, scaleFactor, wallMs);
}

//==============================================================================
// juce::Component

void JuceWindowBridge::paint (juce::Graphics& graphics)
{
    if (frameImage.isValid())
        graphics.drawImageAt (frameImage, 0, 0);
}

void JuceWindowBridge::resized()
{
    syncFrame();
}

void JuceWindowBridge::mouseDown (const juce::MouseEvent& event)
{
    root->onPointerDown (event.source.getIndex(), event.position.x, event.position.y,
                         event.eventTime.toMilliseconds());
    if (textInputActive && !hasKeyboardFocus (false))
    {
        grabKeyboardFocus();
        refreshTextInputTarget();
    }
}

void JuceWindowBridge::mouseDrag (const juce::MouseEvent& event)
{
    root->onPointerMove (event.source.getIndex(), event.position.x, event.position.y,
                         event.eventTime.toMilliseconds());
}

void JuceWindowBridge::mouseUp (const juce::MouseEvent& event)
{
    root->onPointerUp (event.source.getIndex(), event.position.x, event.position.y,
                       event.eventTime.toMilliseconds());
}

void JuceWindowBridge::mouseWheelMove (const juce::MouseEvent& event, const juce::MouseWheelDetails& wheel)
{
    root->onWheel (event.position.x, event.position.y, wheel.deltaX, wheel.deltaY);
}

bool JuceWindowBridge::keyPressed (const juce::KeyPress& key)
{
    using KP = juce::KeyPress;
    gc::Key mapped = gc::Key::tab;
    bool isMapped = true;

    if (key.isKeyCode (KP::backspaceKey))
        mapped = gc::Key::backspace;
    else if (key.isKeyCode (KP::deleteKey))
        mapped = gc::Key::del;
    else if (key.isKeyCode (KP::leftKey))
        mapped = gc::Key::left;
    else if (key.isKeyCode (KP::rightKey))
        mapped = gc::Key::right;
    else if (key.isKeyCode (KP::homeKey))
        mapped = gc::Key::home;
    else if (key.isKeyCode (KP::endKey))
        mapped = gc::Key::end;
    else if (key.isKeyCode (KP::returnKey))
        mapped = gc::Key::enter;
    else if (key.isKeyCode (KP::escapeKey))
        mapped = gc::Key::escape;
    else if (key.isKeyCode (KP::tabKey))
        mapped = gc::Key::tab;
    else
        isMapped = false;

    if (isMapped)
    {
        root->onKey (mapped);
        return true;
    }

    const juce::juce_wchar character = key.getTextCharacter();
    if (character >= 0x20 && character != 0x7f)
    {
        char utf8[5] = {};
        int length = 0;
        const auto codepoint = static_cast<std::uint32_t> (character);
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
        root->onTextInput (utf8);
        return true;
    }

    return false;
}

//==============================================================================
// juce::TextInputTarget

bool JuceWindowBridge::isTextInputActive() const
{
    return textInputActive;
}

juce::Range<int> JuceWindowBridge::getHighlightedRegion() const
{
    gc::String text;
    int start = 0;
    int end = 0;
    if (root->focusedTextForInput (text, start, end))
        return juce::Range<int> (start, end);
    return {};
}

void JuceWindowBridge::setHighlightedRegion (const juce::Range<int>& newRange)
{
    root->setFocusedTextInputSelection (newRange.getStart(), newRange.getEnd());
}

void JuceWindowBridge::setTemporaryUnderlining (const juce::Array<juce::Range<int>>&)
{
}

juce::String JuceWindowBridge::getTextInRange (const juce::Range<int>& range) const
{
    gc::String text;
    int start = 0;
    int end = 0;
    if (! root->focusedTextForInput (text, start, end))
        return {};

    const int length = text.length();
    const int from = std::clamp (range.getStart(), 0, length);
    const int to = std::clamp (range.getEnd(), 0, length);
    if (to <= from)
        return {};
    return toJuceString (text.substring (from, to));
}

void JuceWindowBridge::insertTextAtCaret (const juce::String& textToInsert)
{
    gc::String text;
    int start = 0;
    int end = 0;
    if (! root->focusedTextForInput (text, start, end))
        return;
    root->replaceFocusedTextForInput (start, end, fromJuceString (textToInsert));
}

int JuceWindowBridge::getCaretPosition() const
{
    gc::String text;
    int start = 0;
    int end = 0;
    if (root->focusedTextForInput (text, start, end))
        return end;
    return 0;
}

juce::Rectangle<int> JuceWindowBridge::getCaretRectangleForCharIndex (int) const
{
    return {};
}

int JuceWindowBridge::getTotalNumChars() const
{
    gc::String text;
    int start = 0;
    int end = 0;
    if (root->focusedTextForInput (text, start, end))
        return text.length();
    return 0;
}

int JuceWindowBridge::getCharIndexForPoint (juce::Point<int>) const
{
    return 0;
}

juce::RectangleList<int> JuceWindowBridge::getTextBounds (juce::Range<int>) const
{
    return {};
}

//==============================================================================
// gc::Root::Backend

void JuceWindowBridge::present (const gc::PixelBuffer& buffer)
{
    if (buffer.pixels == nullptr || buffer.width <= 0 || buffer.height <= 0
        || buffer.dirtyW <= 0 || buffer.dirtyH <= 0)
        return;

    if (frameImage.getWidth() != buffer.width || frameImage.getHeight() != buffer.height)
        frameImage = juce::Image (juce::Image::ARGB, buffer.width, buffer.height, true);

    const int x = buffer.dirtyX;
    const int y = buffer.dirtyY;
    const int w = buffer.dirtyW;
    const int h = buffer.dirtyH;

    juce::Image::BitmapData data (frameImage, x, y, w, h, juce::Image::BitmapData::writeOnly);
    for (int row = 0; row < h; ++row)
    {
        const std::uint32_t* source = buffer.pixels
            + static_cast<std::size_t> (y + row) * static_cast<std::size_t> (buffer.width)
            + static_cast<std::size_t> (x);
        std::uint8_t* destination = data.getLinePointer (row);
        if (data.pixelStride == 4)
        {
            std::memcpy (destination, source, static_cast<std::size_t> (w) * sizeof (std::uint32_t));
        }
        else
        {
            for (int col = 0; col < w; ++col)
            {
                const std::uint32_t pixel = source[col];
                std::uint8_t* target = destination + col * data.pixelStride;
                target[0] = static_cast<std::uint8_t> (pixel & 0xFFu);
                target[1] = static_cast<std::uint8_t> ((pixel >> 8) & 0xFFu);
                target[2] = static_cast<std::uint8_t> ((pixel >> 16) & 0xFFu);
                target[3] = static_cast<std::uint8_t> ((pixel >> 24) & 0xFFu);
            }
        }
    }

    repaint (x, y, w, h);
}

void JuceWindowBridge::requestFrame()
{
    if (frameScheduled)
        return;
    frameScheduled = true;
    juce::Component::SafePointer<JuceWindowBridge> safe (this);
    juce::MessageManager::callAsync ([safe]
    {
        if (auto* self = safe.getComponent())
        {
            self->frameScheduled = false;
            if (self->root != nullptr)
                self->root->onFrame();
        }
    });
}

void JuceWindowBridge::post (std::function<void()> fn)
{
    if (! fn)
        return;
    juce::Component::SafePointer<JuceWindowBridge> safe (this);
    juce::MessageManager::callAsync ([safe, fn = std::move (fn)]
    {
        if (safe.getComponent() != nullptr)
            fn();
    });
}

void JuceWindowBridge::startTextInput()
{
    textInputActive = true;
    grabKeyboardFocus();
    refreshTextInputTarget();
}

void JuceWindowBridge::stopTextInput()
{
    textInputActive = false;
    refreshTextInputTarget();
}

void JuceWindowBridge::refreshTextInputTarget()
{
    if (auto* peer = getPeer())
        peer->refreshTextInputTarget();
}

bool JuceWindowBridge::systemFont (bool monospace, bool bold,
                                   std::vector<std::uint8_t>& bytes,
                                   std::string& descriptor, int& faceIndex)
{
    bytes.clear();
    descriptor.clear();
    faceIndex = 0;

#if defined(_WIN32)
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

#elif defined(__ANDROID__)
    const char* family = monospace ? "monospace" : "sans-serif";
    std::string path;
    int collectionIndex = 0;
    bool ok = false;

    AFontMatcher* matcher = AFontMatcher_create();
    if (matcher != nullptr)
    {
        AFontMatcher_setStyle (matcher,
                               bold ? static_cast<uint16_t> (AFONT_WEIGHT_BOLD)
                                    : static_cast<uint16_t> (AFONT_WEIGHT_NORMAL),
                               false);
        const uint16_t sample[] = { 't', 'e', 's', 't' };
        AFont* font = AFontMatcher_match (matcher, family, sample, 4, nullptr);
        if (font != nullptr)
        {
            const char* file = AFont_getFontFilePath (font);
            if (file != nullptr && *file != '\0')
            {
                path = file;
                collectionIndex = static_cast<int> (AFont_getCollectionIndex (font));
                ok = readFontFile (path, bytes);
            }
            AFont_close (font);
        }
        AFontMatcher_destroy (matcher);
    }

    if (! ok)
    {
        const char* candidates[5] = { nullptr, nullptr, nullptr, nullptr, nullptr };
        int candidateCount = 0;
        if (monospace)
        {
            candidates[candidateCount++] = "/system/fonts/DroidSansMono.ttf";
            candidates[candidateCount++] = "/system/fonts/RobotoMono-Regular.ttf";
            candidates[candidateCount++] = "/system/fonts/CutiveMono.ttf";
        }
        else if (bold)
        {
            candidates[candidateCount++] = "/system/fonts/Roboto-Bold.ttf";
            candidates[candidateCount++] = "/system/fonts/RobotoStatic-Bold.ttf";
            candidates[candidateCount++] = "/system/fonts/RobotoStatic-Regular.ttf";
            candidates[candidateCount++] = "/system/fonts/Roboto-Regular.ttf";
        }
        else
        {
            candidates[candidateCount++] = "/system/fonts/Roboto-Regular.ttf";
            candidates[candidateCount++] = "/system/fonts/RobotoStatic-Regular.ttf";
            candidates[candidateCount++] = "/system/fonts/DroidSans.ttf";
        }

        for (int index = 0; index < candidateCount && ! ok; ++index)
        {
            path = candidates[index];
            collectionIndex = 0;
            ok = readFontFile (path, bytes);
        }
    }

    if (! ok)
        return false;

    descriptor = path;
    faceIndex = collectionIndex;
    return true;

#else
    (void) monospace;
    (void) bold;
    return false;
#endif
}

//==============================================================================
// juce::Timer

void JuceWindowBridge::timerCallback()
{
    root->onPoll();
    const int next = root->millisecondsUntilNextTimer();
    const int interval = next < 0 ? 50 : std::clamp (next, 1, 50);
    startTimer (interval);
}
} // namespace gc::ui::shell

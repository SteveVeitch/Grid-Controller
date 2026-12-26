// Story 41 (Epic 3 P1): throwaway host-spike test card.
// Story 45: the stb_truetype implementation moved to ui/fw/StbTruetype.cpp
// (gc_stb_truetype) so gc_ui and the spike share one set of symbols.

#include "ui/fw/SpikeCard.h"

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <utility>

namespace gc
{
namespace
{
constexpr std::uint32_t kBackground = 0xFF12141Au;
constexpr std::uint32_t kPanel = 0xFF1E2230u;
constexpr std::uint32_t kPanelBorder = 0xFF3A4054u;
constexpr std::uint32_t kText = 0xFFE8ECF2u;
constexpr std::uint32_t kDimText = 0xFF98A1B4u;
constexpr std::uint32_t kAccent = 0xFF56D6E8u;
constexpr std::uint32_t kFocus = 0xFFFFC65Cu;

std::size_t utf8PrevPos (const std::string& text, std::size_t pos)
{
    while (pos > 0)
    {
        --pos;
        if ((static_cast<unsigned char> (text[pos]) & 0xC0u) != 0x80u)
            break;
    }
    return pos;
}

std::size_t utf8NextPos (const std::string& text, std::size_t pos)
{
    if (pos >= text.size())
        return text.size();

    ++pos;
    while (pos < text.size() && (static_cast<unsigned char> (text[pos]) & 0xC0u) == 0x80u)
        ++pos;
    return pos;
}

const char* keyName (Key key)
{
    switch (key)
    {
        case Key::backspace: return "backspace";
        case Key::del: return "delete";
        case Key::left: return "left";
        case Key::right: return "right";
        case Key::home: return "home";
        case Key::end: return "end";
        case Key::enter: return "enter";
        case Key::escape: return "escape";
        case Key::tab: return "tab";
    }
    return "unknown";
}
} // namespace

bool SpikeLayout::contains (const Area& area, float x, float y)
{
    return x >= area.x && x < area.x + area.w && y >= area.y && y < area.y + area.h;
}

SpikeCard::SpikeCard (std::function<void (const char*)> logSinkIn)
    : logSink (std::move (logSinkIn))
{
}

void SpikeCard::attachRoot (SpikeRoot& rootIn)
{
    root = &rootIn;
}

SpikeLayout SpikeCard::computeLayout (int width, int height)
{
    SpikeLayout result;
    const float pad = 24.0f;
    const float usable = std::max (160.0f, static_cast<float> (width) - 2.0f * pad);

    result.tap = { pad, 140.0f, std::min (usable, 280.0f), 110.0f };
    result.drag = { pad, 270.0f, 200.0f, 100.0f };
    result.pinch = { pad, 390.0f, 120.0f, 80.0f };
    result.field = { pad, 490.0f, std::min (usable, 320.0f), 44.0f };

    const float panelH = std::min (180.0f, std::max (80.0f, static_cast<float> (height) - 560.0f - 40.0f));
    result.scrollPanel = { pad, 560.0f, std::min (usable, 320.0f), panelH };
    result.scrollTrack = { result.scrollPanel.x + result.scrollPanel.w - 44.0f,
                           result.scrollPanel.y, 44.0f, result.scrollPanel.h };
    return result;
}

void SpikeCard::resized (int logicalWidth, int logicalHeight, float newScale)
{
    logicalW = std::max (1, logicalWidth);
    logicalH = std::max (1, logicalHeight);
    scale = newScale > 0.01f ? newScale : 1.0f;
    layout = computeLayout (logicalW, logicalH);
    scrollOffset = std::clamp (scrollOffset, 0.0f, maxScroll());

    logf ("host-spike: layout w=%d h=%d scale=%.3f tap=%.0f,%.0f drag=%.0f,%.0f field=%.0f,%.0f scrollbar=%.0f,%.0f pinch=%.0f,%.0f",
          logicalW, logicalH, scale,
          layout.tap.x + layout.tap.w * 0.5f, layout.tap.y + layout.tap.h * 0.5f,
          layout.drag.x + layout.drag.w * 0.5f, layout.drag.y + layout.drag.h * 0.5f,
          layout.field.x + layout.field.w * 0.5f, layout.field.y + layout.field.h * 0.5f,
          layout.scrollTrack.x + layout.scrollTrack.w * 0.5f, layout.scrollTrack.y + layout.scrollTrack.h * 0.5f,
          layout.pinch.x + layout.pinch.w * 0.5f, layout.pinch.y + layout.pinch.h * 0.5f);
}

float SpikeCard::maxScroll() const
{
    const float contentHeight = 16.0f * 28.0f + 8.0f;
    return std::max (0.0f, contentHeight - layout.scrollPanel.h);
}

float SpikeCard::thumbTop() const
{
    const float travel = std::max (0.0f, layout.scrollPanel.h - 44.0f);
    const float maximum = maxScroll();
    if (maximum <= 0.0f)
        return layout.scrollPanel.y;
    return layout.scrollPanel.y + (scrollOffset / maximum) * travel;
}

void SpikeCard::logf (const char* fmt, ...) const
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

void SpikeCard::logPointer (const char* op, int pointer, float x, float y, std::int64_t wallMs) const
{
    logf ("host-spike: pointer op=%s pointer=%d x=%.1f y=%.1f wallMs=%lld active=%d",
          op, pointer, x, y, static_cast<long long> (wallMs), static_cast<int> (active.size()));
}

void SpikeCard::setFieldFocused (bool focused)
{
    if (fieldFocused == focused)
        return;

    fieldFocused = focused;
    if (fieldFocused)
    {
        caret = fieldText.size();
        if (root != nullptr)
            root->setTextInputActive (true);
        logf ("host-spike: field focus=on");
    }
    else
    {
        if (root != nullptr)
            root->setTextInputActive (false);
        logf ("host-spike: field focus=off text=\"%s\"", fieldText.c_str());
    }
}

void SpikeCard::insertText (const char* utf8)
{
    if (utf8 == nullptr || *utf8 == '\0' || ! fieldFocused)
        return;

    const std::string insertion (utf8);
    fieldText.insert (caret, insertion);
    caret += insertion.size();
}

void SpikeCard::eraseBeforeCaret()
{
    if (caret == 0)
        return;
    const std::size_t previous = utf8PrevPos (fieldText, caret);
    fieldText.erase (previous, caret - previous);
    caret = previous;
}

void SpikeCard::eraseAfterCaret()
{
    if (caret >= fieldText.size())
        return;
    const std::size_t next = utf8NextPos (fieldText, caret);
    fieldText.erase (caret, next - caret);
}

void SpikeCard::moveCaret (int direction)
{
    if (direction < 0)
        caret = utf8PrevPos (fieldText, caret);
    else
        caret = utf8NextPos (fieldText, caret);
}

void SpikeCard::pointerDown (int pointer, float x, float y, std::int64_t wallMs)
{
    if (active.find (pointer) != active.end())
    {
        ++outOfOrder;
        logf ("host-spike: pointer out-of-order op=down pointer=%d", pointer);
        logPointer ("down", pointer, x, y, wallMs);
        return;
    }

    ActivePointer entry;
    entry.x = x;
    entry.y = y;

    if (fieldFocused && ! SpikeLayout::contains (layout.field, x, y))
        setFieldFocused (false);

    if (SpikeLayout::contains (layout.tap, x, y))
    {
        ++taps;
        logf ("host-spike: tap count=%d pointer=%d", taps, pointer);
    }

    if (SpikeLayout::contains (layout.field, x, y))
    {
        setFieldFocused (true);
        caret = fieldText.size();
    }

    if (SpikeLayout::contains (layout.drag, x, y))
    {
        entry.isDrag = true;
        dragPointer = pointer;
        dragLeftBox = false;
        dragContinued = false;
        dragReleasedOutside = false;
    }

    if (SpikeLayout::contains (layout.scrollTrack, x, y))
    {
        entry.isScroll = true;
        entry.scrollStartY = y;
        entry.scrollStartOffset = scrollOffset;
        scrollPointer = pointer;
    }

    active[pointer] = entry;
    ++streams;
    maxActive = std::max (maxActive, static_cast<int> (active.size()));

    logPointer ("down", pointer, x, y, wallMs);
    if (root != nullptr)
        root->repaint();
}

void SpikeCard::pointerMove (int pointer, float x, float y, std::int64_t wallMs)
{
    auto it = active.find (pointer);
    if (it == active.end())
    {
        ++outOfOrder;
        logf ("host-spike: pointer out-of-order op=move pointer=%d", pointer);
        logPointer ("move", pointer, x, y, wallMs);
        return;
    }

    it->second.x = x;
    it->second.y = y;

    if (it->second.isDrag)
    {
        if (! dragLeftBox && ! SpikeLayout::contains (layout.drag, x, y))
        {
            dragLeftBox = true;
            dragContinued = true;
            logf ("host-spike: drag outside continued=1 pointer=%d", pointer);
        }
    }

    if (it->second.isScroll)
    {
        const float travel = std::max (1.0f, layout.scrollPanel.h - 44.0f);
        const float maximum = maxScroll();
        scrollOffset = std::clamp (it->second.scrollStartOffset
                                       + (y - it->second.scrollStartY) * (maximum / travel),
                                   0.0f, maximum);
    }

    logPointer ("move", pointer, x, y, wallMs);
    if (root != nullptr)
        root->repaint();
}

void SpikeCard::pointerUp (int pointer, float x, float y, std::int64_t wallMs)
{
    auto it = active.find (pointer);
    if (it == active.end())
    {
        ++outOfOrder;
        logf ("host-spike: pointer out-of-order op=up pointer=%d", pointer);
        logPointer ("up", pointer, x, y, wallMs);
        return;
    }

    if (it->second.isDrag)
    {
        dragReleasedOutside = ! SpikeLayout::contains (layout.drag, x, y);
        logf ("host-spike: drag release outside=%d continued=%d pointer=%d",
              dragReleasedOutside ? 1 : 0, dragContinued ? 1 : 0, pointer);
        dragPointer = -1;
    }

    if (it->second.isScroll)
    {
        logf ("host-spike: scrollbar scrollOffset=%.1f", scrollOffset);
        scrollPointer = -1;
    }

    active.erase (it);
    logPointer ("up", pointer, x, y, wallMs);

    if (active.empty() && streams > 0)
        logf ("host-spike: touch summary streams=%d maxSimultaneous=%d outOfOrder=%d",
              streams, maxActive, outOfOrder);

    if (root != nullptr)
        root->repaint();
}

void SpikeCard::magnify (float x, float y, float factor, std::int64_t wallMs)
{
    if (factor > 0.0f)
        zoom = std::clamp (zoom * factor, 0.25f, 4.0f);

    logf ("host-spike: magnify x=%.1f y=%.1f factor=%.4f zoom=%.4f wallMs=%lld",
          x, y, factor, zoom, static_cast<long long> (wallMs));

    if (root != nullptr)
        root->repaint();
}

void SpikeCard::wheel (float x, float y, float dx, float dy)
{
    scrollOffset = std::clamp (scrollOffset + dy * 48.0f, 0.0f, maxScroll());
    logf ("host-spike: wheel x=%.1f y=%.1f dx=%.2f dy=%.2f scrollOffset=%.1f",
          x, y, dx, dy, scrollOffset);

    if (root != nullptr)
        root->repaint();
}

void SpikeCard::textInput (const char* utf8)
{
    logf ("host-spike: text utf8=\"%s\" focused=%d field=\"%s\"",
          utf8 != nullptr ? utf8 : "", fieldFocused ? 1 : 0, fieldText.c_str());
    insertText (utf8);
    if (root != nullptr)
        root->repaint();
}

void SpikeCard::key (Key keyValue)
{
    logf ("host-spike: key %s focused=%d", keyName (keyValue), fieldFocused ? 1 : 0);

    if (fieldFocused)
    {
        switch (keyValue)
        {
            case Key::backspace: eraseBeforeCaret(); break;
            case Key::del: eraseAfterCaret(); break;
            case Key::left: moveCaret (-1); break;
            case Key::right: moveCaret (1); break;
            case Key::home: caret = 0; break;
            case Key::end: caret = fieldText.size(); break;
            case Key::enter:
            case Key::escape: setFieldFocused (false); break;
            case Key::tab: break;
        }
    }

    if (root != nullptr)
        root->repaint();
}

void SpikeCard::paint (SpikeCanvas& canvas)
{
    canvas.fillAll (kBackground);

    auto panel = [&canvas] (const SpikeLayout::Area& area, std::uint32_t fill, std::uint32_t border)
    {
        canvas.fillRect (area.x, area.y, area.w, area.h, fill);
        canvas.strokeRect (area.x, area.y, area.w, area.h, 1.0f, border);
    };

    // Title.
    canvas.drawText (1, "HOST SPIKE - story 41", 24.0f, 14.0f, 18.0f, kText);

    // Three clipped system faces.
    static const char* const clipText = "clipped system face text - the quick brown fox 0123456789";
    static const char* const faceLabels[] = { "sans", "sans-bold", "mono" };
    static const std::uint32_t faceColours[] = { kText, kText, kAccent };
    for (int face = 0; face < 3; ++face)
    {
        const float y = 50.0f + static_cast<float> (face) * 27.0f;
        canvas.fillRect (24.0f, y, 160.0f, 24.0f, kPanel);
        canvas.strokeRect (24.0f, y, 160.0f, 24.0f, 1.0f, kPanelBorder);
        {
            SpikeCanvas::ScopedClip clip (canvas, 24.0f, y, 160.0f, 24.0f);
            canvas.drawText (face, clipText, 28.0f, y + 2.0f, 17.0f, faceColours[face]);
        }
        canvas.drawText (0, faceLabels[face], 192.0f, y + 4.0f, 12.0f, kDimText);
    }

    // Tap-test cell and active pointer crosshairs.
    panel (layout.tap, kPanel, kPanelBorder);
    canvas.drawText (0, "Tap test", layout.tap.x + 10.0f, layout.tap.y + 8.0f, 14.0f, kText);
    {
        char line[160];
        std::snprintf (line, sizeof (line), "taps=%d streams=%d active=%d max=%d outOfOrder=%d",
                       taps, streams, static_cast<int> (active.size()), maxActive, outOfOrder);
        canvas.drawText (2, line, layout.tap.x + 10.0f, layout.tap.y + 32.0f, 11.0f, kDimText);
    }
    for (const auto& entry : active)
    {
        const float px = entry.second.x;
        const float py = entry.second.y;
        canvas.fillRect (px - 8.0f, py - 1.0f, 16.0f, 2.0f, kAccent);
        canvas.fillRect (px - 1.0f, py - 8.0f, 2.0f, 16.0f, kAccent);
    }

    // Drag box.
    panel (layout.drag, kPanel, kPanelBorder);
    canvas.drawText (0, "Drag me", layout.drag.x + 10.0f, layout.drag.y + 8.0f, 14.0f, kText);
    {
        char line[128];
        std::snprintf (line, sizeof (line), "continued=%d releasedOutside=%d",
                       dragContinued ? 1 : 0, dragReleasedOutside ? 1 : 0);
        canvas.drawText (2, line, layout.drag.x + 10.0f, layout.drag.y + 32.0f, 11.0f, kDimText);
    }
    if (dragPointer >= 0)
    {
        auto it = active.find (dragPointer);
        if (it != active.end())
        {
            const float px = it->second.x;
            const float py = it->second.y;
            canvas.fillRect (px - 7.0f, py - 7.0f, 14.0f, 14.0f, kFocus);
        }
    }

    // Pinch target.
    {
        const float cx = layout.pinch.x + layout.pinch.w * 0.5f;
        const float cy = layout.pinch.y + layout.pinch.h * 0.5f;
        const float w = layout.pinch.w * zoom;
        const float h = layout.pinch.h * zoom;
        canvas.fillRect (cx - w * 0.5f, cy - h * 0.5f, w, h, 0xFF2A3A4Au);
        canvas.strokeRect (cx - w * 0.5f, cy - h * 0.5f, w, h, 2.0f, kAccent);
        char line[96];
        std::snprintf (line, sizeof (line), "Pinch zoom x%.2f", zoom);
        canvas.drawText (0, line, layout.pinch.x + layout.pinch.w + 16.0f, layout.pinch.y + 24.0f, 14.0f, kText);
    }

    // Text field.
    panel (layout.field, kPanel, fieldFocused ? kFocus : kPanelBorder);
    {
        SpikeCanvas::ScopedClip clip (canvas, layout.field.x + 6.0f, layout.field.y + 2.0f,
                                      layout.field.w - 12.0f, layout.field.h - 4.0f);
        if (fieldText.empty() && ! fieldFocused)
        {
            canvas.drawText (0, "Tap to type", layout.field.x + 10.0f, layout.field.y + 12.0f, 16.0f, kDimText);
        }
        else
        {
            canvas.drawText (0, fieldText.c_str(), layout.field.x + 10.0f, layout.field.y + 12.0f, 16.0f, kText);
            if (fieldFocused)
            {
                const std::string prefix = fieldText.substr (0, caret);
                const float caretX = layout.field.x + 10.0f + canvas.textWidth (0, prefix.c_str(), 16.0f);
                canvas.fillRect (caretX, layout.field.y + 10.0f, 2.0f, 24.0f, kFocus);
            }
        }
    }

    // Vertical scroll panel and scrollbar.
    panel (layout.scrollPanel, kPanel, kPanelBorder);
    {
        SpikeCanvas::ScopedClip clip (canvas, layout.scrollPanel.x, layout.scrollPanel.y,
                                      layout.scrollPanel.w - 44.0f, layout.scrollPanel.h);
        for (int row = 0; row < 16; ++row)
        {
            const float rowTop = layout.scrollPanel.y + 6.0f + static_cast<float> (row) * 28.0f - scrollOffset;
            if (rowTop + 28.0f < layout.scrollPanel.y || rowTop > layout.scrollPanel.y + layout.scrollPanel.h)
                continue;
            char line[64];
            std::snprintf (line, sizeof (line), "Row %02d - scrollable content", row);
            canvas.drawText (2, line, layout.scrollPanel.x + 8.0f, rowTop + 6.0f, 13.0f, kText);
        }
    }
    {
        const float trackX = layout.scrollTrack.x + 10.0f;
        const float trackW = 24.0f;
        canvas.fillRect (trackX, layout.scrollTrack.y + 4.0f, trackW, layout.scrollTrack.h - 8.0f, 0xFF262B36u);
        canvas.fillRect (trackX, thumbTop(), trackW, 44.0f, scrollPointer >= 0 ? kFocus : 0xFF8A93A6u);
    }

    // Status line.
    float statusY = layout.scrollPanel.y + layout.scrollPanel.h + 14.0f;
    const float safeBottom = root != nullptr ? root->safeAreaBottom() : 0.0f;
    statusY = std::min (statusY, static_cast<float> (logicalH) - safeBottom - 16.0f);
    {
        char line[160];
        std::snprintf (line, sizeof (line), "50-tap cell: %d | zoom %.2f | scroll %.0f | %s",
                       taps, zoom, scrollOffset, fieldFocused ? "field focused" : "field idle");
        canvas.drawText (0, line, 24.0f, statusY, 11.0f, kDimText);
    }
}
}

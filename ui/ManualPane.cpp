#include "ui/ManualPane.h"

#include "ui/AssignPane.h"   // PadUiColours - the shared tokens (ui-framework section 2)
#include "base/String.h"
#include "base/Math.h"
#include "ToolkitTextBridge.h"

namespace gc::ui
{
using Pad = PadUiColours;

namespace
{
constexpr int headingTitleLineH = 32;
constexpr int headingSectionLineH = 24;
constexpr int bodyLineH = 22;
constexpr int leftInset = 8;
constexpr int bulletIndent = 16;
constexpr int bulletDotSize = 6;
constexpr int calloutPadX = 12;
constexpr int calloutPadY = 8;
constexpr int bodyBottomPad = 12;
constexpr int tapSlopPx = 8;

gc::String toJuceString (std::string_view text)
{
    return gc::String (std::string_view (text.data(), text.size()));
}

int textWidth (const juce::Font& font, std::string_view text)
{
    return juce::GlyphArrangement::getStringWidthInt (font, toolkitText (toJuceString (text)));
}

int lineHeightFor (int kindOrdinal)
{
    switch ((int) kindOrdinal)
    {
        case 0: return headingTitleLineH;
        case 1: return headingSectionLineH;
        default: return bodyLineH;
    }
}

using Word = std::pair<std::string_view, bool>;   // the view + bold

std::vector<Word> tokenise (const std::vector<manual::Run>& runs)
{
    std::vector<Word> words;
    for (const auto& run : runs)
    {
        std::string_view rest = run.text;
        while (! rest.empty())
        {
            while (! rest.empty() && rest.front() == ' ')
                rest.remove_prefix (1);
            if (rest.empty())
                break;
            std::size_t end = 0;
            while (end < rest.size() && rest[end] != ' ')
                ++end;
            words.emplace_back (rest.substr (0, end), run.bold);
            rest.remove_prefix (end);
        }
    }
    return words;
}

// Wraps styled runs into lines of words (each word its own Run). The font
// choice follows the word's bold flag.
std::vector<std::vector<manual::Run>> wrapRuns (const std::vector<manual::Run>& runs,
                                                const juce::Font& plainFont, const juce::Font& boldFont,
                                                int maxWidth)
{
    std::vector<std::vector<manual::Run>> wrapped;
    std::vector<manual::Run> current;
    int currentWidth = 0;
    const int spaceWidth = textWidth (plainFont, " ");

    for (const auto& word : tokenise (runs))
    {
        const auto& font = word.second ? boldFont : plainFont;
        const int wordWidth = textWidth (font, word.first);
        if (current.empty())
        {
            current.push_back ({ word.first, word.second });
            currentWidth = wordWidth;
        }
        else if (currentWidth + spaceWidth + wordWidth <= maxWidth)
        {
            current.push_back ({ word.first, word.second });
            currentWidth += spaceWidth + wordWidth;
        }
        else
        {
            wrapped.push_back (current);
            current.clear();
            current.push_back ({ word.first, word.second });
            currentWidth = wordWidth;
        }
    }
    if (! current.empty())
        wrapped.push_back (current);
    if (wrapped.empty())
        wrapped.emplace_back();
    return wrapped;
}

int runWidthInFont (const manual::Run& run, const juce::Font& plainFont, const juce::Font& boldFont)
{
    return textWidth (run.bold ? boldFont : plainFont, run.text);
}
} // namespace

//==============================================================================
ManualPane::ManualPane (Listener& listenerIn)
    : listener (listenerIn)
{
    setOpaque (true);
    setWantsKeyboardFocus (false);
}

juce::Font ManualPane::bodyFont()
{
    return juce::Font (juce::FontOptions (15.0f, juce::Font::plain));
}

juce::Font ManualPane::boldBodyFont()
{
    return juce::Font (juce::FontOptions (15.0f, juce::Font::bold));
}

int ManualPane::chapterCount() const noexcept
{
    return (int) manual::content().chapterCount;
}

void ManualPane::showContents()
{
    chapterIndex = -1;
    scrollY = 0;
    rebuildLayout();
    repaint();
}

void ManualPane::openChapter (int index)
{
    if (index < 0 || index >= chapterCount())
    {
        showContents();
        return;
    }
    chapterIndex = index;
    scrollY = 0;
    rebuildLayout();
    repaint();
}

juce::Rectangle<int> ManualPane::closeCell() const
{
    return getLocalBounds().removeFromTop (headerH).removeFromRight (96).reduced (4, 4);
}

juce::Rectangle<int> ManualPane::contentsCell() const
{
    return getLocalBounds().removeFromTop (headerH).removeFromLeft (104).reduced (4, 4);
}

juce::Rectangle<int> ManualPane::viewportBounds() const
{
    return getLocalBounds().withTrimmedTop (headerH);
}

juce::Rectangle<int> ManualPane::contentsRow (int index) const
{
    if (index < 0 || index >= chapterCount())
        return {};
    const auto vp = viewportBounds();
    const juce::Rectangle<int> area (vp.getX(), vp.getY() + 4 + index * contentsRowH - scrollY, vp.getWidth(), contentsRowH);
    return area.reduced (8, 4);
}

int ManualPane::contentWidthFor (int paneWidth)
{
    return gc::maxOf (40, paneWidth - scrollBarW - 16);
}

int ManualPane::maxScroll() const
{
    return gc::maxOf (0, bodyHeight() - viewportBounds().getHeight());
}

int ManualPane::bodyHeight() const
{
    if (chapterIndex < 0)
        return gc::maxOf (viewportBounds().getHeight(), 8 + chapterCount() * contentsRowH);
    return gc::maxOf (viewportBounds().getHeight(), contentHeight);
}

bool ManualPane::canScrollVertically() const
{
    return bodyHeight() > viewportBounds().getHeight();
}

void ManualPane::setScrollOffset (int y)
{
    const int clamped = gc::clamp (0, maxScroll(), y);
    if (clamped == scrollY)
        return;
    scrollY = clamped;
    repaint();
}

void ManualPane::clampScroll()
{
    scrollY = gc::clamp (0, maxScroll(), scrollY);
}

void ManualPane::scrollBy (int delta)
{
    setScrollOffset (scrollY + delta);
}

std::vector<std::string_view> ManualPane::wrapWords (std::string_view text, bool bold,
                                                     const juce::Font& font, int width)
{
    std::vector<std::string_view> linesOut;
    gc::ignoreUnused (bold);   // the caller passes the matching font (bodyFont / boldBodyFont / heading)

    std::vector<std::string_view> words;
    std::size_t pos = 0;
    while (pos < text.size())
    {
        while (pos < text.size() && text[pos] == ' ')
            ++pos;
        if (pos >= text.size())
            break;
        const std::size_t start = pos;
        while (pos < text.size() && text[pos] != ' ')
            ++pos;
        words.push_back (text.substr (start, pos - start));
    }
    if (words.empty())
        return linesOut;

    const int spaceWidth = textWidth (font, " ");
    std::size_t lineFirstWord = 0;
    int currentWidth = 0;

    auto spanFor = [&words, &text] (std::size_t first, std::size_t last) -> std::string_view
    {
        const auto start = (std::size_t) (words[first].data() - text.data());
        const auto end = (std::size_t) (words[last].data() - text.data()) + words[last].size();
        return text.substr (start, end - start);
    };

    for (std::size_t i = 0; i < words.size(); ++i)
    {
        const int wordWidth = textWidth (font, words[i]);
        if (i == lineFirstWord)
        {
            currentWidth = wordWidth;
        }
        else if (currentWidth + spaceWidth + wordWidth <= width)
        {
            currentWidth += spaceWidth + wordWidth;
        }
        else
        {
            linesOut.push_back (spanFor (lineFirstWord, i - 1));
            lineFirstWord = i;
            currentWidth = wordWidth;
        }
    }
    linesOut.push_back (spanFor (lineFirstWord, words.size() - 1));
    return linesOut;
}

//==============================================================================
void ManualPane::rebuildLayout()
{
    layoutWidth = getWidth();
    layoutChapter = chapterIndex;
    lines.clear();
    contentHeight = 0;

    if (chapterIndex < 0 || chapterIndex >= chapterCount())
        return;

    const int textWidthAvail = contentWidthFor (getWidth());
    const auto& chapter = manual::content().chapters[(std::size_t) chapterIndex];

    const juce::Font titleFont (juce::FontOptions (24.0f, juce::Font::bold));
    const juce::Font sectionFont (juce::FontOptions (17.0f, juce::Font::bold));
    const juce::Font plainFont = bodyFont();
    const juce::Font boldFont = boldBodyFont();

    int y = 0;

    auto appendWrapped = [&] (ItemKind kind, const std::vector<manual::Run>& runs, int x, int maxWidth,
                              int& nextY, int calloutTop, int calloutHeight)
    {
        const auto wrapped = wrapRuns (runs, plainFont, boldFont, maxWidth);
        for (const auto& lineRuns : wrapped)
        {
            Line line;
            line.kind = kind;
            line.runs = lineRuns;
            line.x = x;
            line.y = nextY;
            line.calloutTop = calloutTop;
            line.calloutHeight = calloutHeight;
            lines.push_back (std::move (line));
            nextY += bodyLineH;
        }
    };

    // Chapter heading.
    y += 8;
    {
        Line line;
        line.kind = ItemKind::chapterTitle;
        line.runs.push_back ({ std::string_view (chapter.title), true });
        line.x = leftInset;
        line.y = y;
        lines.push_back (std::move (line));
    }
    y += headingTitleLineH + 6;

    for (std::size_t si = 0; si < chapter.sectionCount; ++si)
    {
        const auto& section = chapter.sections[si];

        y += 14;
        {
            Line line;
            line.kind = ItemKind::sectionTitle;
            line.runs.push_back ({ std::string_view (section.title), true });
            line.x = leftInset;
            line.y = y;
            lines.push_back (std::move (line));
        }
        y += headingSectionLineH + 4;

        for (std::size_t bi = 0; bi < section.blockCount; ++bi)
        {
            const auto& block = section.blocks[bi];
            const auto runs = manual::runsFromMarkup (std::string_view (block.text));
            switch (block.kind)
            {
                case manual::BlockKind::paragraph:
                    appendWrapped (ItemKind::paragraph, runs, leftInset, textWidthAvail, y, 0, 0);
                    y += 10;
                    break;
                case manual::BlockKind::bullet:
                    appendWrapped (ItemKind::bullet, runs, leftInset + bulletIndent, textWidthAvail - bulletIndent, y, 0, 0);
                    y += 4;
                    break;
                case manual::BlockKind::callout:
                {
                    y += 4;
                    const int calloutTop = y;
                    std::vector<manual::Run> withPrefix;
                    withPrefix.push_back ({ "NOTE:", true });
                    withPrefix.insert (withPrefix.end(), runs.begin(), runs.end());
                    const int bodyStart = y + calloutPadY;
                    int nextY = bodyStart;
                    appendWrapped (ItemKind::callout, withPrefix, leftInset + calloutPadX,
                                   textWidthAvail - calloutPadX - 4, nextY, calloutTop, 0);
                    y = nextY + calloutPadY;
                    const int calloutHeight = y - calloutTop;
                    for (auto& line : lines)
                        if (line.kind == ItemKind::callout && line.calloutTop == calloutTop)
                            line.calloutHeight = calloutHeight;
                    y += 8;
                    break;
                }
            }
        }
    }

    contentHeight = y + bodyBottomPad;
    clampScroll();
}

void ManualPane::resized()
{
    if (getWidth() != layoutWidth || chapterIndex != layoutChapter)
        rebuildLayout();
    clampScroll();
}

//==============================================================================
void ManualPane::paint (juce::Graphics& g)
{
    if (getWidth() != layoutWidth || chapterIndex != layoutChapter)
        rebuildLayout();

    g.fillAll (juce::Colour (Pad::background));

    const auto vp = viewportBounds();

    // ---- the reading body (clipped to the viewport; the header paints after
    // so scrolled text can never draw over it) ----
    if (! vp.isEmpty())
    {
        g.saveState();
        g.reduceClipRegion (vp);

        if (chapterIndex < 0)
        {
            // The contents list: full-width 44 dp rows.
            for (int i = 0; i < chapterCount(); ++i)
            {
                const auto cell = contentsRow (i);
                if (! cell.intersects (vp))
                    continue;
                g.setColour (juce::Colour (Pad::buttonIdle));
                g.fillRect (cell);
                g.setColour (juce::Colour (Pad::text));
                g.setFont (15.0f);
                g.drawText (toolkitText (gc::String (manual::content().chapters[(std::size_t) i].title)),
                            cell.reduced (12, 0), juce::Justification::centredLeft, true);
            }
        }
        else
        {
            const juce::Font plainFont = bodyFont();
            const juce::Font boldFont = boldBodyFont();
            const int spaceWidth = textWidth (plainFont, " ");

            for (const auto& line : lines)
            {
                const int lineH = lineHeightFor ((int) line.kind);
                if (line.y + lineH < vp.getY() - 4 || line.y > vp.getBottom() + 4)
                    continue;

                if (line.kind == ItemKind::chapterTitle)
                {
                    g.setColour (juce::Colour (Pad::tierActive));
                    g.setFont (juce::Font (juce::FontOptions (24.0f, juce::Font::bold)));
                }
                else if (line.kind == ItemKind::sectionTitle)
                {
                    g.setColour (juce::Colour (Pad::text));
                    g.setFont (juce::Font (juce::FontOptions (17.0f, juce::Font::bold)));
                }
                else
                {
                    g.setColour (juce::Colour (Pad::text));
                }

                if (line.kind == ItemKind::callout && line.calloutHeight > 0)
                {
                    const int boxY = vp.getY() + line.calloutTop - scrollY;
                    g.setColour (juce::Colour (Pad::rowStripe));
                    g.fillRect (leftInset, boxY, contentWidthFor (getWidth()), line.calloutHeight);
                    g.setColour (juce::Colour (Pad::detailText));
                    g.fillRect (leftInset, boxY, 2, line.calloutHeight);
                    g.setColour (juce::Colour (Pad::text));
                }

                // The line's absolute y inside the scrolled body.
                const int absY = vp.getY() + line.y - scrollY;
                if (line.kind == ItemKind::paragraph || line.kind == ItemKind::bullet || line.kind == ItemKind::callout)
                    g.setFont (plainFont);

                if (line.kind == ItemKind::bullet)
                {
                    g.setColour (juce::Colour (Pad::detailText));
                    g.fillRect (leftInset + 2, absY + (bodyLineH - bulletDotSize) / 2, bulletDotSize, bulletDotSize);
                    g.setColour (juce::Colour (Pad::text));
                }

                int x = line.x;
                for (const auto& run : line.runs)
                {
                    g.setFont (run.bold ? boldFont : (line.kind == ItemKind::chapterTitle
                                                          ? juce::Font (juce::FontOptions (24.0f, juce::Font::bold))
                                                      : line.kind == ItemKind::sectionTitle
                                                          ? juce::Font (juce::FontOptions (17.0f, juce::Font::bold))
                                                          : plainFont));
                    if (run.bold && line.kind != ItemKind::chapterTitle && line.kind != ItemKind::sectionTitle)
                        g.setColour (juce::Colour (Pad::tierActive));
                    else if (line.kind == ItemKind::chapterTitle)
                        g.setColour (juce::Colour (Pad::tierActive));
                    else
                        g.setColour (juce::Colour (Pad::text));
                    g.drawText (toolkitText (toJuceString (run.text)), x, absY, textWidth (g.getCurrentFont(), run.text), lineH,
                                juce::Justification::centredLeft, false);
                    x += runWidthInFont (run, plainFont, boldFont) + spaceWidth;
                }
            }
        }

        // ---- the 44 px scrollbar (painted when the body overflows) ----
        if (canScrollVertically())
        {
            const juce::Rectangle<int> track (getWidth() - scrollBarW, vp.getY(), scrollBarW, vp.getHeight());
            g.setColour (juce::Colour (Pad::rowStripe));
            g.fillRect (track);

            const int body = bodyHeight();
            const int thumbH = gc::maxOf (44, (int) ((std::int64_t) vp.getHeight() * vp.getHeight() / gc::maxOf (1, body)));
            const int travel = vp.getHeight() - thumbH;
            const int range = gc::maxOf (1, body - vp.getHeight());
            const int thumbY = track.getY() + (int) ((std::int64_t) gc::clamp (0, range, scrollY) * travel / range);

            g.setColour (juce::Colour (scrollDrag ? Pad::buttonActive : Pad::buttonIdle));
            g.fillRect (track.getX() + 6, thumbY, scrollBarW - 12, thumbH);
        }
        g.restoreState();
    }

    // ---- the 52 px header ----
    {
        const auto band = getLocalBounds().removeFromTop (headerH);
        g.setColour (juce::Colour (Pad::paneBackground));
        g.fillRect (band);

        const bool chapterView = chapterIndex >= 0;
        if (chapterView)
        {
            const auto cell = contentsCell();
            g.setColour (juce::Colour (Pad::buttonIdle));
            g.fillRect (cell);
            g.setColour (juce::Colour (Pad::text));
            g.setFont (13.0f);
            g.drawText (toolkitText ("CONTENTS"), cell, juce::Justification::centred);
        }

        {
            const auto cell = closeCell();
            g.setColour (juce::Colour (Pad::buttonIdle));
            g.fillRect (cell);
            g.setColour (juce::Colour (Pad::text));
            g.setFont (13.0f);
            g.drawText (toolkitText ("CLOSE"), cell, juce::Justification::centred);
        }

        auto titleArea = band;
        if (chapterView)
            titleArea.removeFromLeft (contentsCell().getRight() + 4);
        else
            titleArea.removeFromLeft (8);
        titleArea.removeFromRight (closeCell().getWidth() + 12);

        gc::String title;
        if (chapterView)
        {
            title = manual::content().chapters[(std::size_t) chapterIndex].title;
        }
        else
        {
            title = "USER MANUAL";
            const gc::String version (manual::content().appVersion);
            if (version.isNotEmpty())
                title += "  v" + version;
        }
        g.setColour (juce::Colour (Pad::text));
        g.setFont (14.0f);
        g.drawFittedText (toolkitText (title), titleArea.reduced (4, 0), juce::Justification::centredLeft, 1, 0.7f);
    }
}

//==============================================================================
int ManualPane::contentsChosenRow (juce::Point<int> position) const
{
    if (chapterIndex >= 0 || ! viewportBounds().contains (position))
        return -1;
    for (int i = 0; i < chapterCount(); ++i)
        if (contentsRow (i).contains (position))
            return i;
    return -1;
}

void ManualPane::mouseDown (const juce::MouseEvent& event)
{
    if (! event.mods.isLeftButtonDown())
        return;
    const auto position = event.position.toInt();

    if (closeCell().contains (position))
    {
        listener.manualCloseRequested();
        return;
    }
    if (chapterIndex >= 0 && contentsCell().contains (position))
    {
        showContents();
        return;
    }

    scrollDrag = true;
    dragStart = event.position;
    dragStartScroll = scrollY;
}

void ManualPane::mouseDrag (const juce::MouseEvent& event)
{
    if (! scrollDrag)
        return;
    const int dy = (int) (dragStart.y - event.position.y);
    setScrollOffset (dragStartScroll + dy);
}

void ManualPane::mouseUp (const juce::MouseEvent& event)
{
    if (! scrollDrag)
        return;
    const bool wasTap = dragStart.getDistanceFrom (event.position) <= (float) tapSlopPx;
    scrollDrag = false;
    if (wasTap)
    {
        const int row = contentsChosenRow (event.position.toInt());
        if (row >= 0)
            openChapter (row);
    }
    repaint();
}

void ManualPane::mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails& wheel)
{
    if (! canScrollVertically())
        return;
    const int delta = (int) (wheel.deltaY * 120.0f);
    if (delta != 0)
        scrollBy (-delta);
}
} // namespace gc::ui

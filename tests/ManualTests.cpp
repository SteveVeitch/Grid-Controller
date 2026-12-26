// Story 23 (owner request): the in-app user manual. These headless cases pin
// the compiled content (ASCII, non-empty, one chapter per tab word), the ONE
// markup reader, the word wrapper's invariants, the pane's 44 dp geometry and
// scroll bounds, and the CLOSE / CONTENTS-row gestures. The doctest main lives
// in PadGridTests.cpp; this is a case-only TU like the other case files.

#include <doctest/doctest.h>

#include <juce_gui_basics/juce_gui_basics.h>

#include <string>
#include <string_view>
#include <vector>

#include "ui/MainView.h"
#include "ui/ManualContent.h"
#include "ui/ManualPane.h"
#include "base/String.h"
#include "base/Time.h"
#include "base/Math.h"
#include "ToolkitTextBridge.h"

namespace
{
// A synthetic left-button mouse event at a component-local position — the
// same shape the other headless UI cases use to drive the real mouse handlers.
juce::MouseEvent makeMouseEvent (juce::Component& component, juce::Point<float> position, std::int64_t eventMs)
{
    auto source = juce::Desktop::getInstance().getMainMouseSource();
    const juce::ModifierKeys mods (juce::ModifierKeys::leftButtonModifier);
    return juce::MouseEvent (source, position, mods, 1.0f,
                             0.0f, 0.0f, 0.0f, 0.0f,
                             &component, &component, gc::ToolkitTime (eventMs), position, gc::ToolkitTime (eventMs), 1, false);
}

struct ManualListener final : public gc::ui::ManualPane::Listener
{
    int closes = 0;
    void manualCloseRequested() override { ++closes; }
};

void checkAscii (std::string_view text)
{
    CHECK_FALSE (text.empty());
    CHECK (gc::ui::manual::isAscii (text));
}
} // namespace

TEST_CASE ("story 23: the compiled manual content is well formed and ASCII-only")
{
    const auto& all = gc::ui::manual::content();
    REQUIRE (all.chapterCount >= 12);
    REQUIRE (all.chapters != nullptr);
    checkAscii (std::string_view (all.appVersion));

    for (std::size_t ci = 0; ci < all.chapterCount; ++ci)
    {
        const auto& chapter = all.chapters[ci];
        checkAscii (std::string_view (chapter.title));
        REQUIRE (chapter.sections != nullptr);
        REQUIRE (chapter.sectionCount >= 1);
        for (std::size_t si = 0; si < chapter.sectionCount; ++si)
        {
            const auto& section = chapter.sections[si];
            checkAscii (std::string_view (section.title));
            REQUIRE (section.blocks != nullptr);
            REQUIRE (section.blockCount >= 1);
            for (std::size_t bi = 0; bi < section.blockCount; ++bi)
            {
                const auto& block = section.blocks[bi];
                checkAscii (std::string_view (block.text));
                // The three declared block kinds are the complete inventory.
                const int kind = (int) block.kind;
                CHECK (kind >= 0);
                CHECK (kind <= 2);
            }
        }
    }
}

TEST_CASE ("story 23: every tab has a chapter and title lookup is whole-word")
{
    for (int t = 0; t < gc::ui::MainView::tabCount; ++t)
        CHECK (gc::ui::manual::chapterIndexForWord (gc::ui::MainView::tabName (t)) >= 0);
    CHECK (gc::ui::manual::chapterIndexForWord ("not a tab word") == -1);
    CHECK (gc::ui::manual::chapterIndexForWord ("") == -1);
    // "Mix" is a chapter, but the longer word "Mixer" is not a whole word in
    // any chapter title (a sub-string match would wrongly find Mix).
    CHECK (gc::ui::manual::chapterIndexForWord ("Mixer") == -1);
}

TEST_CASE ("story 23: the ONE markup reader toggles bold and renders unbalanced markers literally")
{
    {
        const auto runs = gc::ui::manual::runsFromMarkup ("plain text here");
        REQUIRE (runs.size() == 1);
        CHECK_FALSE (runs[0].bold);
        CHECK (runs[0].text == "plain text here");
    }
    {
        const auto runs = gc::ui::manual::runsFromMarkup ("Tap **IMPORT** to add");
        REQUIRE (runs.size() == 3);
        CHECK_FALSE (runs[0].bold);
        CHECK (runs[0].text == "Tap ");
        CHECK (runs[1].bold);
        CHECK (runs[1].text == "IMPORT");
        CHECK_FALSE (runs[2].bold);
        CHECK (runs[2].text == " to add");
    }
    {
        const auto runs = gc::ui::manual::runsFromMarkup ("a ** b");
        REQUIRE (runs.size() == 1);
        CHECK_FALSE (runs[0].bold);
        CHECK (runs[0].text == "a ** b");
    }
    {
        // The empty input is one empty plain run (the ONE reader never throws
        // away a block's run vector).
        const auto runs = gc::ui::manual::runsFromMarkup ("");
        REQUIRE (runs.size() == 1);
        CHECK_FALSE (runs[0].bold);
        CHECK (runs[0].text.empty());
    }
}

TEST_CASE ("story 23: wrapWords keeps words in order, trims edges and never overflows except a lone word")
{
    const std::string_view text = "The manual opens on its contents list. Tap a chapter to read it.";
    const auto font = gc::ui::ManualPane::bodyFont();
    constexpr int width = 140;
    const auto lines = gc::ui::ManualPane::wrapWords (text, false, font, width);
    REQUIRE_FALSE (lines.empty());

    std::string rebuilt;
    for (std::size_t i = 0; i < lines.size(); ++i)
    {
        const auto line = lines[i];
        REQUIRE_FALSE (line.empty());
        CHECK (line.front() != ' ');
        CHECK (line.back() != ' ');
        CHECK (text.find (line) != std::string_view::npos);
        const auto extent = juce::GlyphArrangement::getStringWidthInt (font, gc::toolkitText (gc::String (line.data(), (int) line.size())));
        // A single over-wide word is legal; a multi-word line is not.
        if (line.find (' ') != std::string_view::npos)
            CHECK (extent <= width);
        if (i > 0)
            rebuilt += ' ';
        rebuilt.append (line.data(), line.size());
    }
    // The greedy wrapper joins words with single spaces; collapse the input
    // and require an exact round trip (every word present, in order).
    std::string collapsed;
    bool wasSpace = false;
    for (const char c : text)
    {
        if (c == ' ')
        {
            if (! wasSpace)
                collapsed += ' ';
            wasSpace = true;
        }
        else
        {
            collapsed += c;
            wasSpace = false;
        }
    }
    CHECK (rebuilt == collapsed);
}

TEST_CASE ("story 23: the pane's header cells and contents rows clear 44 dp at every width")
{
    for (const int width : { 355, 401, 748 })
    {
        ManualListener listener;
        gc::ui::ManualPane pane (listener);
        pane.setSize (width, 624);
        pane.showContents();

        const auto bounds = pane.getLocalBounds();
        for (const auto cell : { pane.closeCell(), pane.contentsCell() })
        {
            CHECK (cell.getWidth() >= 44);
            CHECK (cell.getHeight() >= 44);
            CHECK (bounds.contains (cell));
        }
        CHECK_FALSE (pane.canScrollHorizontally());
        CHECK (gc::ui::ManualPane::contentWidthFor (width) == width - gc::ui::ManualPane::scrollBarW - 16);
        CHECK (gc::ui::ManualPane::contentWidthFor (4) == 40);   // the floor

        const int chapters = pane.chapterCount();
        for (int i = 0; i < chapters; ++i)
        {
            const auto row = pane.contentsRow (i);
            CHECK (row.getWidth() >= 48);
            CHECK (row.getHeight() >= 44);
        }
        CHECK (pane.contentsRow (-1).isEmpty());
        CHECK (pane.contentsRow (chapters).isEmpty());
    }
}

TEST_CASE ("story 23: navigation is bounded and an invalid chapter shows the contents")
{
    ManualListener listener;
    gc::ui::ManualPane pane (listener);
    pane.setSize (355, 624);

    pane.showContents();
    CHECK (pane.currentChapter() == -1);
    CHECK (pane.showingContents());
    pane.openChapter (3);
    CHECK (pane.currentChapter() == 3);
    CHECK_FALSE (pane.showingContents());
    pane.openChapter (-1);
    CHECK (pane.currentChapter() == -1);
    pane.openChapter (9999);
    CHECK (pane.currentChapter() == -1);
    pane.openChapter (pane.chapterCount() - 1);
    CHECK (pane.currentChapter() == pane.chapterCount() - 1);
    pane.showContents();
    CHECK (pane.scrollOffset() == 0);
}

TEST_CASE ("story 23: vertical scrolling clamps to the real body height; no horizontal scroll")
{
    ManualListener listener;
    gc::ui::ManualPane pane (listener);
    pane.setSize (355, 624);
    pane.showContents();

    REQUIRE (pane.canScrollVertically());
    CHECK (pane.bodyHeight() > pane.viewportBounds().getHeight());
    CHECK_FALSE (pane.canScrollHorizontally());

    // The longest chapter (by generated line count) still scrolls vertically;
    // every chapter starts at the top and a big scroll clamps exactly.
    for (int ci = 0; ci < pane.chapterCount(); ++ci)
    {
        pane.openChapter (ci);
        CHECK (pane.scrollOffset() == 0);
        const int maxScroll = pane.bodyHeight() - pane.viewportBounds().getHeight();
        pane.setScrollOffset (100000);
        CHECK (pane.scrollOffset() == gc::maxOf (0, maxScroll));
        pane.setScrollOffset (-5);
        CHECK (pane.scrollOffset() == 0);
    }
    CHECK_FALSE (pane.canScrollHorizontally());
}

TEST_CASE ("story 23: CLOSE notifies once; a contents-row tap opens; body taps do nothing")
{
    ManualListener listener;
    gc::ui::ManualPane pane (listener);
    pane.setSize (401, 624);
    pane.showContents();

    const auto closeCentre = pane.closeCell().getCentre().toFloat();
    pane.mouseDown (makeMouseEvent (pane, closeCentre, 100));
    REQUIRE (listener.closes == 1);

    // A tap (down + up at the same point) on a contents row opens that chapter.
    const auto row = pane.contentsRow (4);
    const auto rowCentre = row.getCentre().toFloat();
    pane.mouseDown (makeMouseEvent (pane, rowCentre, 101));
    pane.mouseUp (makeMouseEvent (pane, rowCentre, 102));
    CHECK (pane.currentChapter() == 4);

    // While reading, a tap on the body (below the header) changes nothing and
    // issues no listener callback.
    const juce::Point<float> bodyPoint ((float) (pane.getWidth() / 2), (float) (pane.headerH + 40));
    pane.mouseDown (makeMouseEvent (pane, bodyPoint, 103));
    pane.mouseUp (makeMouseEvent (pane, bodyPoint, 104));
    CHECK (pane.currentChapter() == 4);
    CHECK (listener.closes == 1);
}

TEST_CASE ("story 23: the generated content carries the project version")
{
    const auto* version = gc::ui::manual::content().appVersion;
    REQUIRE (version != nullptr);
    CHECK (std::string_view (version).size() > 0);
    // The generator's --version comes from PROJECT_VERSION. The pin is
    // deliberate: a version bump must update both the build and this test.
    CHECK (std::string_view (version) == "1.0.1");
}

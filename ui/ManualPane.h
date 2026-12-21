#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include <cstddef>
#include <string_view>
#include <vector>

#include "ui/ManualContent.h"

namespace gc::ui
{
//==============================================================================
// Story 23: the shared user manual overlay - a full-pane child of MainView
// (AD-1: one component, both shells host it; no shell fork). Not an eighth
// tab: the Library pane's ? cell opens it over the pane, the transport strip
// and the tab bar; MainView keeps the playback-only warning band uncovered.
//
// Reads the compiled manual content (ui/ManualContent.h); owns only
// UI-transient state (the open chapter, the scroll offset). No engine, doc,
// container or undo interaction (AD-24).
//
// Layout: a 52 px header (CONTENTS cell top left in a chapter view, CLOSE cell
// top right, the title between them) and a vertical-only reading body with a
// painted 44 px scrollbar. Content text is wrapped to W - 44 - 16, so nothing
// ever extends horizontally. Tokens only (ui-framework section 2): background,
// paneBackground, rowStripe, text, detailText, buttonIdle, buttonActive.
//==============================================================================
class ManualPane final : public juce::Component
{
public:
    class Listener
    {
    public:
        virtual ~Listener() = default;
        virtual void manualCloseRequested() = 0;
    };

    explicit ManualPane (Listener& listenerIn);

    // View control. The contents list is the entry view; each chapter has a
    // CONTENTS cell back. Any out-of-range chapter index shows the contents.
    void showContents();
    void openChapter (int index);

    [[nodiscard]] int currentChapter() const noexcept { return chapterIndex; }   // -1 = contents
    [[nodiscard]] int chapterCount() const noexcept;
    [[nodiscard]] bool showingContents() const noexcept { return chapterIndex < 0; }

    // Geometry (public so the headless tests can assert the 44 dp floor and
    // drive the gestures by position; pane-local coordinates).
    static constexpr int headerH = 52;
    static constexpr int contentsRowH = 52;
    static constexpr int scrollBarW = 44;

    [[nodiscard]] juce::Rectangle<int> closeCell() const;
    [[nodiscard]] juce::Rectangle<int> contentsCell() const;
    [[nodiscard]] juce::Rectangle<int> viewportBounds() const;
    [[nodiscard]] juce::Rectangle<int> contentsRow (int index) const;
    [[nodiscard]] int bodyHeight() const;
    [[nodiscard]] bool canScrollVertically() const;
    [[nodiscard]] bool canScrollHorizontally() const noexcept { return false; }
    [[nodiscard]] int scrollOffset() const noexcept { return scrollY; }
    void setScrollOffset (int y);

    [[nodiscard]] static int contentWidthFor (int paneWidth);

    // The ONE word-wrapper (pure; exposed for the headless tests): greedy
    // word-boundary wrapping with no line wider than `width` unless a single
    // word is wider than the whole line.
    static std::vector<std::string_view> wrapWords (std::string_view text, bool bold,
                                                    const juce::Font& font, int width);

    static juce::Font bodyFont();
    static juce::Font boldBodyFont();

    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;

private:
    enum class ItemKind { chapterTitle, sectionTitle, paragraph, bullet, callout };

    struct Line
    {
        ItemKind kind = ItemKind::paragraph;
        std::vector<manual::Run> runs;
        int x = 0;
        int y = 0;
        int calloutTop = 0;
        int calloutHeight = 0;
    };

    void rebuildLayout();
    void clampScroll();
    void scrollBy (int delta);
    [[nodiscard]] int maxScroll() const;
    [[nodiscard]] int contentsChosenRow (juce::Point<int> position) const;

    Listener& listener;
    int chapterIndex = -1;   // UI-transient: -1 = the contents list
    int scrollY = 0;
    bool scrollDrag = false;
    juce::Point<float> dragStart;
    int dragStartScroll = 0;
    int layoutWidth = -1;
    int layoutChapter = -2;
    std::vector<Line> lines;
    int contentHeight = 0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ManualPane)
};
} // namespace gc::ui

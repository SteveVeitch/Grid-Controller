#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include <vector>
#include "base/String.h"
#include "base/Math.h"
#include "ToolkitTextBridge.h"

namespace gc::ui
{
// The shared UI palette (story 6): one place, so the grid and the pane never
// drift. juce::Colour from a uint32 is constexpr in JUCE 9.
struct PadUiColours
{
    static constexpr std::uint32_t background    = 0xff101418;
    static constexpr std::uint32_t paneBackground = 0xff181c22;
    static constexpr std::uint32_t rowStripe     = 0xff1d222a;
    static constexpr std::uint32_t text          = 0xffe8ecf2;
    static constexpr std::uint32_t detailText    = 0xff8a94a2;
    static constexpr std::uint32_t padAssigned   = 0xff2e8b57;   // sea green: an assigned pad's body
    static constexpr std::uint32_t padUnassigned = 0xff23282f;   // near-black: visibly unassigned
    static constexpr std::uint32_t padMutedOverlay = 0xcc1a1e24;  // the mute flag's rendered veil
    static constexpr std::uint32_t padPlaying    = 0xff39d353;   // bright border: the RT playing mask
    static constexpr std::uint32_t padSelected   = 0xffe8a33d;   // orange border: UI-transient selection
    static constexpr std::uint32_t buttonIdle    = 0xff23282f;
    static constexpr std::uint32_t buttonActive  = 0xff2e8b57;
    static constexpr std::uint32_t tierActive    = 0xffffb454;   // story 8: the Accent amber (ui-framework §2) on the TierRow's active segment
    static constexpr std::uint32_t rtTeal        = 0xff4dd4c6;   // story 10: the ui-framework §2 Playing token — reserved exclusively for RT telemetry (the record button's capturing state)
    static constexpr std::uint32_t dangerRefusal = 0xffff6f61;   // ui-framework §2: Danger / refusal
    // Story 14: the eight track colours (ui-framework §2's shared palette —
    // the sequencer, the session grid, the arrange lanes and the mixer strips
    // read the same row; indexed by the track's doc position).
    static constexpr std::uint32_t trackColours[8] =
    {
        0xffffb454,   // Kick
        0xffff8f6b,   // Snare
        0xffffd27a,   // Hats
        0xff9be5b4,   // Perc
        0xff6aa9ff,   // Bass
        0xffb48cff,   // Chords
        0xffff9ecb,   // Vox
        0xff7fe0d8,   // FX
    };
};

// CAP-4's assignment chooser (story 6): a minimal library list over the
// story-4 index read path — the shell pushes the index entries in, the owner
// taps one, and the shell applies the program command (AD-10; story 7's
// SetPadProgramCommand) and updates the grid's assigned flag from the doc
// (its one home, AD-24). The pane is the grid's child, shown only in assign
// mode with a pad selected; the story-7 program editor embeds the SAME class
// as its layer picker — no second picker anywhere.
class AssignPane final : public juce::Component
                       , private juce::ListBoxModel
{
public:
    struct Entry
    {
        gc::String name;
        gc::String hashHex;
    };

    class Listener
    {
    public:
        virtual ~Listener() = default;
        virtual void assignPaneChosen (const gc::String& hashHex) = 0;
        virtual void assignPaneCancelled() = 0;
    };

    explicit AssignPane (Listener& listenerIn)
        : listener (listenerIn),
          list ("Assign", this)
    {
        setOpaque (true);

        list.setRowHeight (32);
        list.setMultipleSelectionEnabled (false);
        list.setColour (juce::ListBox::backgroundColourId, juce::Colour (PadUiColours::paneBackground));
        addAndMakeVisible (list);

        cancelButton.onClick = [this]
        {
            listener.assignPaneCancelled();
        };
        addAndMakeVisible (cancelButton);
    }

    // The library snapshot (name + hash per entry) — the story-4 index's
    // content, re-read by the shell (AD-26: the index is the one home for
    // names/tags; nothing here persists).
    void setEntries (const std::vector<Entry>& entriesIn)
    {
        entries = entriesIn;
        list.updateContent();
        repaint();
    }

    void setCaption (const gc::String& captionIn)
    {
        if (caption != captionIn)
        {
            caption = captionIn;
            repaint();
        }
    }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (juce::Colour (PadUiColours::paneBackground));
        g.setColour (juce::Colour (PadUiColours::text));
        g.setFont (16.0f);
        g.drawText (toolkitText (caption), getCaptionBounds(), juce::Justification::centredLeft);
    }

    void resized() override
    {
        const auto captionBounds = getCaptionBounds();
        cancelButton.setBounds (getLocalBounds().removeFromBottom (34).reduced (8, 2).removeFromRight (90));
        auto listBounds = getLocalBounds();
        listBounds.removeFromTop (captionBounds.getBottom() + 4);
        listBounds.removeFromBottom (36);
        list.setBounds (listBounds);
    }

private:
    [[nodiscard]] juce::Rectangle<int> getCaptionBounds() const
    {
        return getLocalBounds().removeFromTop (24).reduced (8, 0);
    }

    //==========================================================================
    // juce::ListBoxModel
    //==========================================================================
    int getNumRows() override
    {
        return (int) entries.size();
    }

    void paintListBoxItem (int rowNumber, juce::Graphics& g, int width, int height, bool rowIsSelected) override
    {
        gc::ignoreUnused (rowIsSelected);
        if (rowNumber < 0 || rowNumber >= (int) entries.size())
            return;

        g.fillAll (juce::Colour (rowNumber % 2 == 0 ? PadUiColours::paneBackground : PadUiColours::rowStripe));
        const auto& entry = entries[(std::size_t) rowNumber];

        g.setColour (juce::Colour (PadUiColours::text));
        g.setFont (18.0f);
        g.drawText (toolkitText (entry.name), juce::Rectangle<int> (8, 0, width - 16, height / 2), juce::Justification::centredLeft);

        g.setFont (12.0f);
        g.setColour (juce::Colour (PadUiColours::detailText));
        g.drawText (toolkitText (entry.hashHex), juce::Rectangle<int> (8, height / 2, width - 16, height / 2),
                    juce::Justification::centredLeft);
    }

    void listBoxItemClicked (int row, const juce::MouseEvent&) override
    {
        if (row < 0 || row >= (int) entries.size())
            return;
        listener.assignPaneChosen (entries[(std::size_t) row].hashHex);
    }

    Listener& listener;
    gc::String caption;
    std::vector<Entry> entries;
    juce::ListBox list;
    juce::TextButton cancelButton { "Cancel" };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (AssignPane)
};
} // namespace gc::ui

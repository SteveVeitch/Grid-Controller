#pragma once

#include "ui/fw/All.h"

#include <algorithm>
#include <cmath>
#include <vector>
#include "base/String.h"
#include "base/Math.h"

namespace gc::ui
{
// The shared UI palette (story 6): one place, so the grid and the pane never
// drift. gc::Colour from a uint32 is constexpr.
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
    static constexpr std::uint32_t tierActive    = 0xffffb454;   // story 8: the Accent amber (ui-framework section 2) on the TierRow's active segment
    static constexpr std::uint32_t rtTeal        = 0xff4dd4c6;   // story 10: the ui-framework section 2 Playing token — reserved exclusively for RT telemetry (the record button's capturing state)
    static constexpr std::uint32_t dangerRefusal = 0xffff6f61;   // ui-framework section 2: Danger / refusal
    // Story 14: the eight track colours (ui-framework section 2's shared palette —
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
//
// Story 47: painted list (no toolkit listbox/button) inside the vertical-only
// viewport widget: 32 px striped rows with the name and hash, chosen on the
// pointer-up over the row that was pressed; the caption and the Cancel cell
// are painted by the pane itself.
class AssignPane final : public gc::Component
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
          list(),
          body (*this)
    {
        setOpaque (true);

        list.setScrollBarsShown (true, false, true, false);
        list.setScrollBarThickness (44);
        list.setSingleStepSizes (44, 44);
        list.setScrollOnDragMode (gc::Viewport::ScrollOnDragMode::never);
        list.setViewedComponent (&body, false);
        addAndMakeVisible (list);
    }

    // The library snapshot (name + hash per entry) — the story-4 index's
    // content, re-read by the shell (AD-26: the index is the one home for
    // names/tags; nothing here persists).
    void setEntries (const std::vector<Entry>& entriesIn)
    {
        entries = entriesIn;
        updateListGeometry();
        body.repaint();
        list.repaint();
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

    // Story 47 test seams: the painted row body (events target it directly), a
    // row's bounds in that body's local coordinates, and the list scroll offset.
    [[nodiscard]] gc::Component& listBody() noexcept { return body; }
    [[nodiscard]] gc::Rect<int> entryRowBounds (int row) const noexcept
    {
        return gc::Rect<int> (0, row * rowHeight, body.getWidth(), rowHeight);
    }
    [[nodiscard]] int listScrollY() const noexcept { return list.getViewPositionY(); }

    void paint (gc::Graphics& g) override
    {
        g.fillAll (gc::Colour (PadUiColours::paneBackground));
        g.setColour (gc::Colour (PadUiColours::text));
        g.setFont (gc::Font (16.0f));
        g.drawText (caption, getCaptionBounds(), gc::Justification::centredLeft, true);

        const gc::Rect<int> cancel = getCancelBounds();
        g.setColour (gc::Colour (PadUiColours::buttonIdle));
        g.fillRect (cancel);
        g.setColour (gc::Colour (PadUiColours::text));
        g.drawRect (cancel, 1);
        g.setFont (gc::Font (18.0f));
        g.drawText (gc::String ("Cancel"), cancel, gc::Justification::centred, false);
    }

    void resized() override
    {
        const auto captionBounds = getCaptionBounds();
        auto listBounds = getLocalBounds();
        listBounds.removeFromTop (captionBounds.getBottom() + 4);
        listBounds.removeFromBottom (36);
        list.setBounds (listBounds);
        updateListGeometry();
    }

    void mouseDown (const gc::MouseEvent& event) override
    {
        cancelPressed = getCancelBounds().contains (event.position.toInt());
    }

    void mouseUp (const gc::MouseEvent& event) override
    {
        const bool wasPressed = cancelPressed;
        cancelPressed = false;
        if (wasPressed && getCancelBounds().contains (event.position.toInt()))
            listener.assignPaneCancelled();
    }

private:
    static constexpr int rowHeight = 32;

    class ListBody final : public gc::Component
    {
    public:
        explicit ListBody (AssignPane& ownerIn) : owner (ownerIn) {}

        void paint (gc::Graphics& g) override
        {
            const int width = getWidth();
            const int height = getHeight();
            g.fillAll (gc::Colour (PadUiColours::paneBackground));

            const int count = (int) owner.entries.size();
            for (int row = 0; row < count; ++row)
            {
                const int top = row * rowHeight;
                if (top >= height)
                    break;

                g.setColour (gc::Colour (row % 2 == 0 ? PadUiColours::paneBackground : PadUiColours::rowStripe));
                g.fillRect (gc::Rect<int> (0, top, width, rowHeight));

                const auto& entry = owner.entries[(std::size_t) row];
                g.setColour (gc::Colour (PadUiColours::text));
                g.setFont (gc::Font (18.0f));
                g.drawText (entry.name, gc::Rect<int> (8, top, width - 16, rowHeight / 2),
                            gc::Justification::centredLeft, true);

                g.setFont (gc::Font (12.0f));
                g.setColour (gc::Colour (PadUiColours::detailText));
                g.drawText (entry.hashHex, gc::Rect<int> (8, top + rowHeight / 2, width - 16, rowHeight / 2),
                            gc::Justification::centredLeft, true);
            }
        }

        void mouseDown (const gc::MouseEvent& event) override
        {
            pressedRow = rowAt (event.position.y);
            dragStartScreenY = event.getScreenPosition().y;
            viewStartY = owner.list.getViewPositionY();
            moved = false;
        }

        void mouseDrag (const gc::MouseEvent& event) override
        {
            // Story 47 QA: the toolkit list flick-scrolled on a vertical drag;
            // keep that gesture here (gc::Viewport itself has no drag-to-scroll).
            // Measured in root/screen coordinates: the body's local origin moves
            // with viewY while it scrolls, so local y would feed back into itself.
            const float dy = dragStartScreenY - event.getScreenPosition().y;
            if (! moved && std::abs (dy) > (float) tapSlopPx)
                moved = true;
            if (moved)
                owner.list.setViewPositionY (viewStartY + static_cast<int> (std::lround (dy)));
        }

        void mouseUp (const gc::MouseEvent& event) override
        {
            const int row = rowAt (event.position.y);
            const int pressed = pressedRow;
            const bool wasMoved = moved;
            pressedRow = -1;
            moved = false;
            if (! wasMoved && row == pressed && row >= 0 && row < (int) owner.entries.size())
                owner.listener.assignPaneChosen (owner.entries[(std::size_t) row].hashHex);
        }

    private:
        static constexpr int tapSlopPx = 8;

        [[nodiscard]] int rowAt (float y) const noexcept
        {
            if (y < 0.0f)
                return -1;
            return static_cast<int> (static_cast<int> (y) / rowHeight);
        }

        AssignPane& owner;
        int pressedRow = -1;
        float dragStartScreenY = 0.0f;
        int viewStartY = 0;
        bool moved = false;
    };

    [[nodiscard]] gc::Rect<int> getCaptionBounds() const noexcept
    {
        return getLocalBounds().removeFromTop (24).reduced (8, 0);
    }

    [[nodiscard]] gc::Rect<int> getCancelBounds() const noexcept
    {
        auto bottom = getLocalBounds().removeFromBottom (34);
        return bottom.reduced (8, 2).removeFromRight (90);
    }

    void updateListGeometry()
    {
        const int listH = list.getHeight();
        const int rowsH = (int) entries.size() * rowHeight;
        const int bodyH = std::max (rowsH, listH);
        const int bar = list.getScrollBarThickness();
        const int bodyW = std::max (0, list.getWidth() - (bodyH > listH ? bar : 0));
        if (body.getWidth() != bodyW || body.getHeight() != bodyH)
            body.setSize (bodyW, bodyH);
    }

    Listener& listener;
    gc::String caption;
    std::vector<Entry> entries;
    gc::Viewport list;
    ListBody body;
    bool cancelPressed = false;

    GC_DECLARE_NON_COPYABLE (AssignPane)
};
} // namespace gc::ui

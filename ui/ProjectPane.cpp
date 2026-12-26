#include "ui/ProjectPane.h"

#include "ui/AssignPane.h"   // PadUiColours - the shared tokens (ui-framework section 2)
#include "base/String.h"
#include "base/StringArray.h"
#include "base/Math.h"
#include "ToolkitTextBridge.h"

namespace gc::ui
{
using Pad = PadUiColours;

ProjectPane::ProjectPane (Listener& listenerIn)
    : listener (listenerIn)
{
    setOpaque (true);
    setWantsKeyboardFocus (false);

    listViewport.setViewedComponent (&listContent, false);
    listViewport.setScrollBarsShown (true, false, true, false);
    listViewport.setScrollBarThickness (scrollBarW);
    listViewport.setSingleStepSizes (44, 44);
    listViewport.setScrollOnDragMode (juce::Viewport::ScrollOnDragMode::never);
    addAndMakeVisible (listViewport);

    renameField.setColour (juce::TextEditor::backgroundColourId, juce::Colour (Pad::paneBackground));
    renameField.setColour (juce::TextEditor::outlineColourId, juce::Colour (Pad::rowStripe));
    renameField.setColour (juce::TextEditor::focusedOutlineColourId, juce::Colour (Pad::tierActive));
    renameField.setColour (juce::TextEditor::textColourId, juce::Colour (Pad::text));
    renameField.setFont (juce::FontOptions (14.0f));
    renameField.setTextToShowWhenEmpty ("new project name", juce::Colour (Pad::detailText));
    renameField.onTextChange = [this]
    {
        if (renameRefusal_.isNotEmpty())
        {
            renameRefusal_.clear();
            renameField.setColour (juce::TextEditor::outlineColourId, juce::Colour (Pad::rowStripe));
        }
        repaint();
    };
    renameField.setVisible (false);
    addChildComponent (renameField);
}

void ProjectPane::setProjects (const gc::StringArray& names, const gc::String& active)
{
    names_ = names;
    active_ = active;
    bool keep = false;
    for (const auto& name : names_)
        if (name.equalsIgnoreCase (selected_))
        {
            keep = true;
            selected_ = name;
            break;
        }
    if (! keep)
    {
        selected_ = gc::String();
        for (const auto& name : names_)
            if (name.equalsIgnoreCase (active_))
            {
                selected_ = name;
                break;
            }
        if (selected_.isEmpty() && ! names_.isEmpty())
            selected_ = names_[0];
    }
    if (pendingDelete_.isNotEmpty())
    {
        bool present = false;
        for (const auto& name : names_)
            if (name.equalsIgnoreCase (pendingDelete_))
            {
                present = true;
                break;
            }
        if (! present)
        {
            pendingDelete_ = gc::String();
            listViewport.setVisible (true);
        }
    }
    if (renaming_)
    {
        if (renameDraft_ != selected_)
            cancelRename();
    }
    layoutList();
    repaint();
}

bool ProjectPane::actionEnabled (int index) const
{
    if (selected_.isEmpty())
        return false;
    const bool isOpenProject = selected_.equalsIgnoreCase (active_);
    switch (index)
    {
        case 0: return ! isOpenProject;   // OPEN
        case 1: return isOpenProject;     // RENAME (open project)
        case 2: return isOpenProject;     // DUPLICATE (open project)
        case 3: return ! isOpenProject;   // DEL (the open project cannot be deleted)
        case 4: return isOpenProject;     // RESET (open project only)
        default: return false;
    }
}

juce::Rectangle<int> ProjectPane::header() const
{
    return getLocalBounds().removeFromTop (headerH);
}

juce::Rectangle<int> ProjectPane::closeCell() const
{
    return header().removeFromRight (72).reduced (4, 4);
}

juce::Rectangle<int> ProjectPane::newCell() const
{
    auto h = header();
    h.removeFromRight (72);
    return h.removeFromRight (72).reduced (4, 4);
}

juce::Rectangle<int> ProjectPane::actionRow() const
{
    return getLocalBounds().withTrimmedTop (headerH).removeFromTop (rowH);
}

juce::Rectangle<int> ProjectPane::actionCell (int index) const
{
    auto row = actionRow().reduced (4, 4);
    const int gap = 4;
    const int usable = row.getWidth() - (actionCount - 1) * gap;
    const int cellW = gc::maxOf (44, usable / actionCount);
    return { row.getX() + index * (cellW + gap), row.getY(), cellW, row.getHeight() };
}

juce::Rectangle<int> ProjectPane::listArea() const
{
    return getLocalBounds().withTrimmedTop (headerH + rowH);
}

juce::Rectangle<int> ProjectPane::listViewportBounds() const
{
    return listArea().reduced (4, 4);
}

juce::Rectangle<int> ProjectPane::rowRect (int index) const
{
    const auto area = listViewportBounds();
    const int scroll = listViewport.isVisible() ? listViewport.getViewPositionY() : 0;
    return { area.getX(), area.getY() + index * listRowH - scroll,
             gc::maxOf (44, listContent.getWidth() > 0 ? listContent.getWidth() : area.getWidth() - scrollBarW),
             listRowH };
}

juce::Rectangle<int> ProjectPane::renameRow() const
{
    return actionRow();
}

juce::Rectangle<int> ProjectPane::renameFieldCell() const
{
    auto row = renameRow().reduced (4, 4);
    row.removeFromRight (72);
    row.removeFromRight (72);
    return row;
}

juce::Rectangle<int> ProjectPane::renameDoneCell() const
{
    auto row = renameRow().reduced (4, 4);
    row.removeFromRight (72);
    return row.removeFromRight (72);
}

juce::Rectangle<int> ProjectPane::renameCancelCell() const
{
    return renameRow().reduced (4, 4).removeFromRight (72);
}

juce::Rectangle<int> ProjectPane::deleteCardBounds() const
{
    auto area = listArea().reduced (8, 8);
    if (area.getHeight() < 220)
        area = listArea().reduced (4, 4);
    return area;
}

juce::Rectangle<int> ProjectPane::deleteConfirmCell() const
{
    auto bottom = deleteCardBounds().removeFromBottom (rowH).reduced (4, 4);
    return bottom.removeFromLeft (96);
}

juce::Rectangle<int> ProjectPane::deleteCancelCell() const
{
    auto bottom = deleteCardBounds().removeFromBottom (rowH).reduced (4, 4);
    return bottom.removeFromRight (96);
}

void ProjectPane::layoutList()
{
    listViewport.setBounds (listViewportBounds());
    for (int pass = 0; pass < 2; ++pass)
    {
        const int w = gc::maxOf (1, listViewport.getMaximumVisibleWidth());
        const int h = gc::maxOf (listViewport.getMaximumVisibleHeight(), names_.size() * listRowH);
        if (listContent.getWidth() != w || listContent.getHeight() != h)
            listContent.setSize (w, h);
    }
}

void ProjectPane::resized()
{
    layoutList();
    if (renaming_)
        renameField.setBounds (renameFieldCell());
}

bool ProjectPane::rowSelected (int index) const
{
    return index >= 0 && index < names_.size() && names_[index].equalsIgnoreCase (selected_);
}

int ProjectPane::rowAt (int y) const
{
    if (names_.isEmpty() || y < 0)
        return -1;
    const int row = y / listRowH;
    return row >= 0 && row < names_.size() ? row : -1;
}

void ProjectPane::selectRow (int index)
{
    if (index < 0 || index >= names_.size())
        return;
    selected_ = names_[index];
    renameRefusal_.clear();
    repaint();
}

void ProjectPane::commitRename()
{
    const gc::String trimmed = fromToolkitText (renameField.getText()).trim();
    if (trimmed.isEmpty())
    {
        renameRefusal_ = "enter a project name";
        renameField.setColour (juce::TextEditor::outlineColourId, juce::Colour (Pad::dangerRefusal));
        repaint();
        return;
    }
    const gc::String target = trimmed;
    const bool unchanged = target == selected_;
    cancelRename();
    if (! unchanged)
        listener.projectRenameRequested (target);
}

void ProjectPane::cancelRename()
{
    renaming_ = false;
    renameDraft_.clear();
    renameRefusal_.clear();
    renameField.setVisible (false);
    renameField.setText (toolkitText (gc::String()), false);
    renameField.setColour (juce::TextEditor::outlineColourId, juce::Colour (Pad::rowStripe));
    layoutList();
    repaint();
}

void ProjectPane::setPendingDelete (const gc::String& name)
{
    pendingDelete_ = name;
    // Story 35 follow-up (cover hands-check): the confirmation card is painted
    // by the pane, so the list Viewport child would cover it and swallow its
    // taps. Hide the list while the card is up; restore it when the card goes.
    listViewport.setVisible (pendingDelete_.isEmpty());
    repaint();
}

void ProjectPane::visibilityChanged()
{
    if (! isVisible())
    {
        if (renaming_)
            cancelRename();
        if (pendingDelete_.isNotEmpty())
            setPendingDelete ({});
    }
}

void ProjectPane::mouseDown (const juce::MouseEvent& event)
{
    if (! event.mods.isLeftButtonDown())
        return;
    const auto position = event.position.toInt();

    if (renaming_)
    {
        if (renameDoneCell().contains (position))
        {
            commitRename();
            return;
        }
        if (renameCancelCell().contains (position))
        {
            cancelRename();
            return;
        }
        return;
    }

    if (pendingDelete_.isNotEmpty())
    {
        if (deleteConfirmCell().contains (position))
        {
            const gc::String name = pendingDelete_;
            setPendingDelete ({});
            listener.projectDeleteRequested (name);
            return;
        }
        if (deleteCancelCell().contains (position))
        {
            setPendingDelete ({});
            return;
        }
        return;
    }

    if (newCell().contains (position))
    {
        listener.projectCreateRequested();
        return;
    }
    if (closeCell().contains (position))
    {
        listener.projectCloseRequested();
        setVisible (false);
        if (auto* parent = getParentComponent())
            parent->repaint();
        return;
    }

    for (int i = 0; i < actionCount; ++i)
        if (actionCell (i).contains (position))
        {
            if (! actionEnabled (i))
                return;
            switch (i)
            {
                case 0: listener.projectOpenRequested (selected_); return;
                case 1:
                    renaming_ = true;
                    renameDraft_ = selected_;
                    renameRefusal_.clear();
                    renameField.setText (toolkitText (selected_), false);
                    renameField.setBounds (renameFieldCell());
                    renameField.setVisible (true);
                    repaint();
                    return;
                case 2: listener.projectDuplicateRequested(); return;
                case 3:
                    setPendingDelete (selected_);
                    return;
                case 4: listener.projectResetRequested(); return;
                default: return;
            }
        }

    if (listArea().contains (position))
    {
        const int scroll = listViewport.isVisible() ? listViewport.getViewPositionY() : 0;
        const int localY = position.y - listViewportBounds().getY() + scroll;
        selectRow (rowAt (localY));
        return;
    }
}

void ProjectPane::listMouseDown (const juce::MouseEvent& event)
{
    if (! event.mods.isLeftButtonDown() || renaming_ || pendingDelete_.isNotEmpty())
        return;
    selectRow (rowAt ((int) event.position.y));
}

void ProjectPane::paintList (juce::Graphics& g)
{
    g.fillAll (juce::Colour (Pad::paneBackground));
    for (int i = 0; i < names_.size(); ++i)
    {
        auto row = juce::Rectangle<int> (0, i * listRowH, listContent.getWidth(), listRowH);
        const bool isActive = names_[i].equalsIgnoreCase (active_);
        const bool isSelected = rowSelected (i);
        g.setColour (juce::Colour (isActive ? Pad::rowStripe : Pad::paneBackground));
        g.fillRect (row);
        if (isActive)
        {
            g.setColour (juce::Colour (Pad::tierActive));
            g.fillRect (row.removeFromLeft (4));
        }
        if (isSelected)
        {
            g.setColour (juce::Colour (Pad::tierActive));
            g.drawRect (juce::Rectangle<int> (0, i * listRowH, listContent.getWidth(), listRowH), 2);
        }
        g.setColour (juce::Colour (Pad::text));
        g.setFont (juce::Font (juce::FontOptions (15.0f, isActive ? juce::Font::bold : juce::Font::plain)));
        g.drawText (toolkitText (names_[i]), row.reduced (12, 0), juce::Justification::centredLeft, true);
    }
}

void ProjectPane::paint (juce::Graphics& g)
{
    g.fillAll (juce::Colour (Pad::background));
    auto bounds = getLocalBounds();
    g.setColour (juce::Colour (Pad::paneBackground));
    g.fillRect (bounds);

    // Header: title readout, NEW and CLOSE.
    {
        const auto h = header();
        g.setColour (juce::Colour (Pad::rowStripe));
        g.fillRect (h);
        g.setColour (juce::Colour (Pad::text));
        g.setFont (juce::Font (juce::FontOptions (16.0f, juce::Font::bold)));
        auto title = h.reduced (12, 0);
        title.removeFromRight (144);
        g.drawText (toolkitText (titleText()), title, juce::Justification::centredLeft);

        const auto newC = newCell();
        g.setColour (juce::Colour (Pad::tierActive));
        g.fillRect (newC);
        g.setColour (juce::Colour (Pad::background));
        g.setFont (13.0f);
        g.drawText (toolkitText ("NEW"), newC, juce::Justification::centred);

        const auto closeC = closeCell();
        g.setColour (juce::Colour (Pad::buttonIdle));
        g.fillRect (closeC);
        g.setColour (juce::Colour (Pad::text));
        g.drawText (toolkitText ("CLOSE"), closeC, juce::Justification::centred);
    }

    // Action row or the rename row in its place.
    if (renaming_)
    {
        const auto done = renameDoneCell();
        g.setColour (juce::Colour (Pad::tierActive));
        g.fillRect (done);
        g.setColour (juce::Colour (Pad::background));
        g.setFont (13.0f);
        g.drawText (toolkitText ("DONE"), done, juce::Justification::centred);

        const auto cancel = renameCancelCell();
        g.setColour (juce::Colour (Pad::buttonIdle));
        g.fillRect (cancel);
        g.setColour (juce::Colour (Pad::text));
        g.drawText (toolkitText ("CANCEL"), cancel, juce::Justification::centred);
    }
    else
    {
        for (int i = 0; i < actionCount; ++i)
        {
            const auto cell = actionCell (i);
            const bool enabled = actionEnabled (i);
            const bool destructive = i == 3 || i == 4;
            g.setColour (juce::Colour (enabled ? (destructive ? Pad::dangerRefusal : Pad::buttonIdle)
                                               : Pad::paneBackground));
            g.fillRect (cell);
            if (destructive)
            {
                g.setColour (juce::Colour (enabled ? Pad::dangerRefusal : Pad::rowStripe));
                g.drawRect (cell, 1);
            }
            g.setColour (juce::Colour (enabled ? (destructive ? Pad::background : Pad::text)
                                               : Pad::detailText));
            g.setFont (12.0f);
            g.drawFittedText (toolkitText (actionText (i)), cell.reduced (2, 0), juce::Justification::centred, 1, 0.7f);
        }
    }

    // The list's empty state (the Viewport's content paints the rows).
    if (names_.isEmpty())
    {
        g.setColour (juce::Colour (Pad::detailText));
        g.setFont (14.0f);
        g.drawText (toolkitText ("no projects yet - tap NEW"), listArea().reduced (12), juce::Justification::centred);
    }

    // The delete confirmation card (modal; not adjacent to the DEL cell).
    if (pendingDelete_.isNotEmpty())
    {
        const auto card = deleteCardBounds();
        g.setColour (juce::Colour (Pad::paneBackground));
        g.fillRect (card);
        g.setColour (juce::Colour (Pad::dangerRefusal));
        g.drawRect (card, 2);
        g.setColour (juce::Colour (Pad::text));
        g.setFont (juce::Font (juce::FontOptions (14.0f, juce::Font::bold)));
        auto body = card.reduced (10, 8);
        g.drawText (toolkitText (deleteTitleText()), body.removeFromTop (28), juce::Justification::centredLeft);
        g.setColour (juce::Colour (Pad::detailText));
        g.setFont (juce::Font (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(), 12.0f,
                                                  juce::Font::plain)));
        g.drawFittedText (toolkitText (deleteBodyText (pendingDelete_)), body.withTrimmedBottom (rowH + 4),
                          juce::Justification::topLeft, 8, 1.0f);

        const auto del = deleteConfirmCell();
        g.setColour (juce::Colour (Pad::dangerRefusal));
        g.fillRect (del);
        g.setColour (juce::Colour (Pad::background));
        g.setFont (13.0f);
        g.drawText (toolkitText ("DELETE"), del, juce::Justification::centred);

        const auto cancel = deleteCancelCell();
        g.setColour (juce::Colour (Pad::buttonIdle));
        g.fillRect (cancel);
        g.setColour (juce::Colour (Pad::text));
        g.drawText (toolkitText ("CANCEL"), cancel, juce::Justification::centred);
    }
}
} // namespace gc::ui

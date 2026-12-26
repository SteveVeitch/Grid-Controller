#include "ui/ConfirmCard.h"

#include "ui/AssignPane.h"

namespace gc::ui
{
using Pad = PadUiColours;

ConfirmCard::ConfirmCard (Listener& listenerIn)
    : listener (listenerIn)
{
    setOpaque (false);
    setWantsKeyboardFocus (true);
}

void ConfirmCard::showCard (const gc::String& titleIn, const gc::String& messageIn,
                            const gc::String& confirmLabelIn, const gc::String& cancelLabelIn)
{
    titleText = titleIn;
    messageText = messageIn;
    confirmText = confirmLabelIn;
    cancelText = cancelLabelIn;
    pressed = Pressed::none;
    setVisible (true);
    toFront (false);
    grabKeyboardFocus();
    repaint();
}

void ConfirmCard::hideCard()
{
    if (! isVisible())
        return;
    pressed = Pressed::none;
    setVisible (false);
    giveAwayKeyboardFocus();
    repaint();
}

gc::Rect<int> ConfirmCard::cardBounds() const
{
    const int w = gc::minOf (560, gc::maxOf (0, getWidth() - 16));
    const int h = gc::minOf (240, gc::maxOf (0, getHeight() - 16));
    const gc::Rect<int> area (0, 0, w, h);
    const gc::Rect<int> local = getLocalBounds();
    return area.translated ((local.getWidth() - w) / 2, (local.getHeight() - h) / 2);
}

gc::Rect<int> ConfirmCard::titleArea() const
{
    auto inner = cardBounds().reduced (12, 10);
    return inner.removeFromTop (28);
}

gc::Rect<int> ConfirmCard::bodyArea() const
{
    auto inner = cardBounds().reduced (12, 10);
    inner.removeFromTop (28);
    return inner.withTrimmedBottom (rowH + 4);
}

gc::Rect<int> ConfirmCard::confirmCell() const
{
    auto bottom = cardBounds().removeFromBottom (rowH).reduced (4, 4);
    return bottom.removeFromLeft (cellW);
}

gc::Rect<int> ConfirmCard::cancelCell() const
{
    auto bottom = cardBounds().removeFromBottom (rowH).reduced (4, 4);
    return bottom.removeFromRight (cellW);
}

void ConfirmCard::paint (gc::Graphics& g)
{
    // The veil over the pane beneath (the card is a full-pane overlay).
    g.fillAll (gc::Colour (0xb0101418u));

    const auto card = cardBounds();
    g.setColour (gc::Colour (Pad::paneBackground));
    g.fillRect (card);
    g.setColour (gc::Colour (Pad::dangerRefusal));
    g.drawRect (card, 2);

    g.setColour (gc::Colour (Pad::text));
    g.setFont (gc::Font (14.0f, gc::Font::bold));
    g.drawText (titleText, titleArea(), gc::Justification::centredLeft, true);

    g.setColour (gc::Colour (Pad::detailText));
    g.setFont (gc::Font (gc::Font::getDefaultMonospacedFontName(), 12.0f, gc::Font::plain));
    g.drawFittedText (messageText, bodyArea(), gc::Justification::topLeft, 8, 1.0f);

    const auto confirm = confirmCell();
    g.setColour (gc::Colour (Pad::dangerRefusal));
    g.fillRect (confirm);
    g.setColour (gc::Colour (Pad::background));
    g.setFont (13.0f);
    g.drawText (confirmText, confirm, gc::Justification::centred, true);

    const auto cancel = cancelCell();
    g.setColour (gc::Colour (Pad::buttonIdle));
    g.fillRect (cancel);
    g.setColour (gc::Colour (Pad::text));
    g.drawText (cancelText, cancel, gc::Justification::centred, true);
}

void ConfirmCard::mouseDown (const gc::MouseEvent& event)
{
    if (! event.mods.isLeftButtonDown())
        return;
    const auto position = event.position.toInt();
    if (confirmCell().contains (position))
        pressed = Pressed::confirm;
    else if (cancelCell().contains (position))
        pressed = Pressed::cancel;
    else
        pressed = Pressed::none;
}

void ConfirmCard::mouseUp (const gc::MouseEvent& event)
{
    const Pressed wasPressed = pressed;
    pressed = Pressed::none;
    if (wasPressed == Pressed::none)
        return;
    const auto position = event.position.toInt();
    if (wasPressed == Pressed::confirm && confirmCell().contains (position))
        listener.confirmCardChosen (true);
    else if (wasPressed == Pressed::cancel && cancelCell().contains (position))
        listener.confirmCardChosen (false);
}

bool ConfirmCard::keyPressed (gc::Key key)
{
    if (key == gc::Key::escape)
    {
        listener.confirmCardChosen (false);
        return true;
    }
    return false;
}
} // namespace gc::ui

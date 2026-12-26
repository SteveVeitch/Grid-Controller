// Story 46 (Epic 3 P3): TextEditor implementation.
#include "ui/fw/TextEditor.h"

#include "ui/fw/Graphics.h"
#include "ui/fw/Root.h"

#include <algorithm>
#include <cmath>

namespace gc
{
TextEditor::TextEditor()
{
    colours[backgroundColourId] = Colour (0x1FFFFFFFu);
    colours[outlineColourId] = Colour (0x00000000u);
    colours[focusedOutlineColourId] = Colour (0x00000000u);
    colours[textColourId] = Colour (0xFF000000u);
    colours[highlightColourId] = Colour (0x4022AAFFu);
    setWantsKeyboardFocus (true);
}

void TextEditor::setText (const String& newText, bool sendTextChange)
{
    const bool changed = newText != text;
    text = newText;
    caret = text.length();
    selectionStart = caret;
    selectionEnd = caret;
    repaint();
    if (sendTextChange && changed && onTextChange)
    {
        onTextChange();
    }
}

void TextEditor::setFont (const Font& newFont)
{
    font = newFont;
    repaint();
}

void TextEditor::setIndents (int left, int top)
{
    leftIndent = std::max (0, left);
    topIndent = std::max (0, top);
    repaint();
}

void TextEditor::setTextToShowWhenEmpty (const String& textToShow, Colour colour)
{
    placeholder = textToShow;
    placeholderColour = colour;
    repaint();
}

void TextEditor::setColour (int colourId, Colour newColour)
{
    if (colourId >= 0 && colourId < static_cast<int> (numColourIds))
    {
        colours[colourId] = newColour;
        repaint();
    }
}

Colour TextEditor::findColour (int colourId) const
{
    if (colourId >= 0 && colourId < static_cast<int> (numColourIds))
    {
        return colours[colourId];
    }
    return Colour (0xFF000000u);
}

void TextEditor::selectAll()
{
    selectionStart = 0;
    selectionEnd = text.length();
    caret = selectionEnd;
    repaint();
}

void TextEditor::setCaretPosition (int position)
{
    const int length = text.length();
    caret = std::clamp (position, 0, length);
    selectionStart = caret;
    selectionEnd = caret;
    repaint();
}

Rect<int> TextEditor::textBox() const
{
    const int w = std::max (0, getWidth() - 2 * leftIndent);
    const int h = std::max (0, getHeight() - 2 * topIndent);
    return Rect<int> (leftIndent, topIndent, w, h);
}

int TextEditor::widthOfPrefix (int count) const
{
    const int length = text.length();
    const int clamped = std::clamp (count, 0, length);
    if (clamped <= 0)
    {
        return 0;
    }
    return static_cast<int> (std::lround (static_cast<double> (font.getStringWidth (text.substring (0, clamped)))));
}

int TextEditor::indexAtX (int localX) const
{
    const Rect<int> box = textBox();
    const int length = text.length();
    const int caretX = widthOfPrefix (caret);
    int scrollX = 0;
    if (caretX > box.w)
    {
        scrollX = caretX - box.w + 2;
    }
    const int contentX = localX - box.x + scrollX;

    int bestIndex = 0;
    int bestDistance = std::abs (contentX);
    for (int i = 1; i <= length; ++i)
    {
        const int distance = std::abs (widthOfPrefix (i) - contentX);
        if (distance <= bestDistance)
        {
            bestDistance = distance;
            bestIndex = i;
        }
    }
    return bestIndex;
}

void TextEditor::selectWordAt (int index)
{
    const int length = text.length();
    if (length <= 0)
    {
        return;
    }
    int pos = index;
    if (pos >= length)
    {
        pos = length - 1;
    }
    if (pos < 0)
    {
        pos = 0;
    }

    const auto charClass = [] (char32_t c) -> int
    {
        const bool word = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z')
                       || (c >= '0' && c <= '9') || c == '_';
        if (word)
        {
            return 1;
        }
        if (c != ' ' && c != '\t')
        {
            return 2;
        }
        return 0;
    };

    const int cls = charClass (text[pos]);
    int start = pos;
    while (start > 0 && charClass (text[start - 1]) == cls)
    {
        --start;
    }
    int end = pos + 1;
    while (end < length && charClass (text[end]) == cls)
    {
        ++end;
    }
    selectionStart = start;
    selectionEnd = end;
    caret = end;
}

void TextEditor::notifyTextChanged()
{
    repaint();
    if (onTextChange)
    {
        onTextChange();
    }
}

void TextEditor::clearSelection (int newCaret)
{
    caret = newCaret;
    selectionStart = newCaret;
    selectionEnd = newCaret;
}

void TextEditor::deleteRange (int start, int end)
{
    const int length = text.length();
    const int from = std::clamp (std::min (start, end), 0, length);
    const int to = std::clamp (std::max (start, end), 0, length);
    if (from >= to)
    {
        clearSelection (from);
        return;
    }
    text = text.substring (0, from) + text.substring (to);
    clearSelection (from);
    notifyTextChanged();
}

void TextEditor::deleteSelection()
{
    if (selectionEnd > selectionStart)
    {
        deleteRange (selectionStart, selectionEnd);
    }
}

void TextEditor::insertString (const String& inserted)
{
    const int length = text.length();
    const int from = std::clamp (std::min (selectionStart, selectionEnd), 0, length);
    const int to = std::clamp (std::max (selectionStart, selectionEnd), 0, length);
    text = text.substring (0, from) + inserted + text.substring (to);
    clearSelection (from + inserted.length());
    notifyTextChanged();
}

void TextEditor::textInput (const String& input)
{
    if (input.isEmpty())
    {
        return;
    }
    insertString (input);
}

bool TextEditor::textForInput (String& outText, int& outStart, int& outEnd) const
{
    outText = text;
    outStart = std::min (selectionStart, selectionEnd);
    outEnd = std::max (selectionStart, selectionEnd);
    return true;
}

void TextEditor::replaceTextForInput (int start, int end, const String& inserted)
{
    const int length = text.length();
    const int from = std::clamp (std::min (start, end), 0, length);
    const int to = std::clamp (std::max (start, end), 0, length);
    if (from == to && inserted.isEmpty())
    {
        return;
    }
    text = text.substring (0, from) + inserted + text.substring (to);
    clearSelection (from + inserted.length());
    notifyTextChanged();
}

void TextEditor::setTextInputSelection (int start, int end)
{
    const int length = text.length();
    selectionStart = std::clamp (std::min (start, end), 0, length);
    selectionEnd = std::clamp (std::max (start, end), 0, length);
    caret = selectionEnd;
    repaint();
}

bool TextEditor::keyPressed (Key key)
{
    const int length = text.length();
    const bool hasSelection = selectionEnd > selectionStart;

    switch (key)
    {
        case Key::backspace:
            if (hasSelection)
            {
                deleteSelection();
            }
            else if (caret > 0)
            {
                deleteRange (caret - 1, caret);
            }
            return true;

        case Key::del:
            if (hasSelection)
            {
                deleteSelection();
            }
            else if (caret < length)
            {
                deleteRange (caret, caret + 1);
            }
            return true;

        case Key::left:
            clearSelection (hasSelection ? selectionStart : std::max (0, caret - 1));
            repaint();
            return true;

        case Key::right:
            clearSelection (hasSelection ? selectionEnd : std::min (length, caret + 1));
            repaint();
            return true;

        case Key::home:
            clearSelection (0);
            repaint();
            return true;

        case Key::end:
            clearSelection (length);
            repaint();
            return true;

        case Key::enter:
            if (onReturnKey)
            {
                onReturnKey();
            }
            return true;

        case Key::escape:
            if (onEscapeKey)
            {
                onEscapeKey();
            }
            return true;

        case Key::tab:
            return true;
    }
    return false;
}

void TextEditor::mouseDown (const MouseEvent& event)
{
    grabKeyboardFocus();

    const bool isDouble = event.eventWallMs >= lastTapWallMs
        && (event.eventWallMs - lastTapWallMs) <= 400
        && event.position.getDistanceFrom (lastTapPosition) <= 10.0f;
    lastTapWallMs = event.eventWallMs;
    lastTapPosition = event.position;

    const int index = indexAtX (static_cast<int> (std::floor (event.position.x)));
    clearSelection (index);
    dragAnchor = index;
    dragging = true;
    if (isDouble)
    {
        selectWordAt (index);
        dragAnchor = caret;
    }
    repaint();
}

void TextEditor::mouseDrag (const MouseEvent& event)
{
    if (! dragging)
    {
        return;
    }
    const int index = indexAtX (static_cast<int> (std::floor (event.position.x)));
    caret = index;
    selectionStart = std::min (dragAnchor, index);
    selectionEnd = std::max (dragAnchor, index);
    repaint();
}

void TextEditor::mouseUp (const MouseEvent&)
{
    dragging = false;
}

void TextEditor::focusGained()
{
    repaint();
    if (Root* root = getRoot())
    {
        root->setTextInputActive (true);
    }
}

void TextEditor::focusLost()
{
    if (Root* root = getRoot())
    {
        root->setTextInputActive (false);
    }
    repaint();
    if (onFocusLost)
    {
        onFocusLost();
    }
}

void TextEditor::paint (Graphics& graphics)
{
    const Rect<int> local = getLocalBounds();
    graphics.setColour (findColour (backgroundColourId));
    graphics.fillRect (local);

    graphics.setColour (findColour (hasKeyboardFocus() ? focusedOutlineColourId : outlineColourId));
    graphics.drawRect (local, 1);

    const Rect<int> box = textBox();
    if (box.w <= 0 || box.h <= 0)
    {
        return;
    }

    graphics.saveState();
    graphics.reduceClipRegion (box);

    const int caretX = widthOfPrefix (caret);
    int scrollX = 0;
    if (caretX > box.w)
    {
        scrollX = caretX - box.w + 2;
    }

    if (selectionEnd > selectionStart)
    {
        const int x1 = widthOfPrefix (selectionStart) - scrollX;
        const int x2 = widthOfPrefix (selectionEnd) - scrollX;
        const int x0 = std::max (x1, -box.x);
        const int x3 = std::min (x2, box.w + box.x);
        if (x3 > x0)
        {
            graphics.setColour (findColour (highlightColourId));
            graphics.fillRect (Rect<int> (box.x + x0, box.y, x3 - x0, box.h));
        }
    }

    graphics.setFont (font);

    if (text.isEmpty() && ! hasKeyboardFocus() && placeholder.isNotEmpty())
    {
        graphics.setColour (placeholderColour);
        graphics.drawText (placeholder, box, Justification::centredLeft, false);
    }
    else if (text.isNotEmpty())
    {
        graphics.setColour (findColour (textColourId));
        const int fullWidth = widthOfPrefix (text.length());
        const int drawWidth = std::max (fullWidth + 2, box.w);
        graphics.drawText (text, Rect<int> (box.x - scrollX, box.y, drawWidth, box.h),
                           Justification::centredLeft, false);
    }

    if (hasKeyboardFocus())
    {
        graphics.setColour (findColour (textColourId));
        const int x = box.x + caretX - scrollX;
        graphics.fillRect (Rect<int> (x, box.y, 1, box.h));
    }

    graphics.restoreState();
}
} // namespace gc

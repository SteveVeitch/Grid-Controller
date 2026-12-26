// Story 46 (Epic 3 P3): single-line text editor widget (D46-d, owner call Q-k).
// A tap places the caret; a double tap selects the word. Text entry arrives
// through Root::onTextInput / Root::onKey when the editor holds keyboard focus.
#pragma once

#include "ui/fw/Colour.h"
#include "ui/fw/Component.h"
#include "ui/fw/Font.h"

#include <cstdint>
#include <functional>

namespace gc
{
class Graphics;

class TextEditor final : public Component
{
public:
    enum ColourId
    {
        backgroundColourId = 0,
        outlineColourId,
        focusedOutlineColourId,
        textColourId,
        highlightColourId,
        numColourIds
    };

    TextEditor();
    ~TextEditor() override = default;

    void setText (const String& newText, bool sendTextChange = false);
    String getText() const { return text; }
    void setFont (const Font& newFont);
    Font getFont() const noexcept { return font; }
    void setIndents (int left, int top);
    int getLeftIndent() const noexcept { return leftIndent; }
    int getTopIndent() const noexcept { return topIndent; }
    void setTextToShowWhenEmpty (const String& textToShow, Colour colour);
    void setColour (int colourId, Colour newColour);
    Colour findColour (int colourId) const;
    void selectAll();
    void setCaretPosition (int position);
    int getCaretPosition() const noexcept { return caret; }
    int getSelectionStart() const noexcept { return selectionStart; }
    int getSelectionEnd() const noexcept { return selectionEnd; }

    std::function<void()> onTextChange;
    std::function<void()> onReturnKey;
    std::function<void()> onEscapeKey;
    std::function<void()> onFocusLost;

    bool textForInput (String& outText, int& outStart, int& outEnd) const override;
    void replaceTextForInput (int start, int end, const String& inserted) override;
    void setTextInputSelection (int start, int end) override;

    void paint (Graphics&) override;
    void mouseDown (const MouseEvent&) override;
    void mouseDrag (const MouseEvent&) override;
    void mouseUp (const MouseEvent&) override;
    void focusGained() override;
    void focusLost() override;
    bool keyPressed (Key) override;
    void textInput (const String&) override;

private:
    void notifyTextChanged();
    void deleteSelection();
    void deleteRange (int start, int end);
    void insertString (const String& inserted);
    void clearSelection (int newCaret);
    void selectWordAt (int index);
    int widthOfPrefix (int count) const;
    int indexAtX (int localX) const;
    Rect<int> textBox() const;

    String text;
    String placeholder;
    Colour placeholderColour = Colour (0x80000000u);
    Font font;
    Colour colours[static_cast<int> (numColourIds)];
    int leftIndent = 4;
    int topIndent = 2;
    int caret = 0;
    int selectionStart = 0;
    int selectionEnd = 0;
    int dragAnchor = 0;
    bool dragging = false;
    std::int64_t lastTapWallMs = -100000000;
    Point<float> lastTapPosition;
};
} // namespace gc

// Story 48 (Epic 3 P4): the shared in-app confirmation card (D48-c, blueprint
// 1.5). A full-pane overlay owned by MainView (the manual overlay's pattern),
// shown for the remove-track confirmation: same title and message the toolkit
// dialogs used, the same two labels (title case as the dialogs had), the
// action cell filled with the danger token and placed at the opposite end of
// the row from Cancel (ui-framework section 5 item 11 - not adjacent).
// The card paints the veil and the card; a tap on the veil does nothing.
#pragma once

#include "ui/fw/All.h"

#include "base/String.h"

namespace gc::ui
{
class ConfirmCard final : public gc::Component
{
public:
    class Listener
    {
    public:
        virtual ~Listener() = default;
        virtual void confirmCardChosen (bool confirmed) = 0;
    };

    explicit ConfirmCard (Listener& listenerIn);

    // View control: sets the text and shows the card with keyboard focus.
    void showCard (const gc::String& titleIn, const gc::String& messageIn,
                   const gc::String& confirmLabelIn, const gc::String& cancelLabelIn);
    void hideCard();

    [[nodiscard]] const gc::String& title() const noexcept { return titleText; }
    [[nodiscard]] const gc::String& message() const noexcept { return messageText; }
    [[nodiscard]] const gc::String& confirmLabel() const noexcept { return confirmText; }
    [[nodiscard]] const gc::String& cancelLabel() const noexcept { return cancelText; }

    static constexpr int cellW = 112;
    static constexpr int rowH = 52;

    [[nodiscard]] gc::Rect<int> cardBounds() const;
    [[nodiscard]] gc::Rect<int> titleArea() const;
    [[nodiscard]] gc::Rect<int> bodyArea() const;
    [[nodiscard]] gc::Rect<int> confirmCell() const;
    [[nodiscard]] gc::Rect<int> cancelCell() const;

    void paint (gc::Graphics& g) override;
    void mouseDown (const gc::MouseEvent& event) override;
    void mouseUp (const gc::MouseEvent& event) override;
    bool keyPressed (gc::Key key) override;

private:
    enum class Pressed { none, confirm, cancel };

    Listener& listener;
    gc::String titleText;
    gc::String messageText;
    gc::String confirmText;
    gc::String cancelText;
    Pressed pressed = Pressed::none;

    GC_DECLARE_NON_COPYABLE (ConfirmCard)
};
} // namespace gc::ui

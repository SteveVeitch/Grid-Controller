// Story 47 (Epic 3 P3): temporary host bridge that presents the migrated
// gc::ui::MainView (ui/fw component tree) inside the still-toolkit shell
// window. It owns a gc::Root with a backend that copies the Root back buffer
// into a juce::Image, forwards the toolkit's mouse/wheel/key/pinch events to
// Root and implements juce::TextInputTarget so the OS IME and soft keyboard
// keep driving the focused gc::TextEditor. Deleted by the second of stories
// 48 and 49.
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include "ui/fw/Root.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace gc::ui
{
class MainView;
}

namespace gc::ui::shell
{
class JuceWindowBridge final : public juce::Component,
                               public juce::TextInputTarget,
                               private gc::Root::Backend,
                               private juce::Timer
{
public:
    explicit JuceWindowBridge (std::unique_ptr<gc::ui::MainView> viewToOwn);
    ~JuceWindowBridge() override;

    gc::ui::MainView* view() const noexcept { return viewPtr; }

    // Logical, bridge-local pinch focal point (the Android shell converts the
    // physical gesture focus to logical local coordinates first).
    void forwardPinch (float localX, float localY, std::int64_t wallMs, float scaleFactor);

    // Re-applies the current component size to Root and paints one frame
    // synchronously (the Android display-settle path).
    void syncFrame();

    // juce::Component
    void paint (juce::Graphics& graphics) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent& event) override;
    void mouseDrag (const juce::MouseEvent& event) override;
    void mouseUp (const juce::MouseEvent& event) override;
    void mouseWheelMove (const juce::MouseEvent& event, const juce::MouseWheelDetails& wheel) override;
    bool keyPressed (const juce::KeyPress& key) override;

    // juce::TextInputTarget
    bool isTextInputActive() const override;
    juce::Range<int> getHighlightedRegion() const override;
    void setHighlightedRegion (const juce::Range<int>& newRange) override;
    void setTemporaryUnderlining (const juce::Array<juce::Range<int>>& underlinedRegions) override;
    juce::String getTextInRange (const juce::Range<int>& range) const override;
    void insertTextAtCaret (const juce::String& textToInsert) override;
    int getCaretPosition() const override;
    juce::Rectangle<int> getCaretRectangleForCharIndex (int characterIndex) const override;
    int getTotalNumChars() const override;
    int getCharIndexForPoint (juce::Point<int> point) const override;
    juce::RectangleList<int> getTextBounds (juce::Range<int> textRange) const override;

private:
    // gc::Root::Backend
    void present (const gc::PixelBuffer& buffer) override;
    void requestFrame() override;
    void post (std::function<void()> fn) override;
    void startTextInput() override;
    void stopTextInput() override;
    bool systemFont (bool monospace, bool bold,
                     std::vector<std::uint8_t>& bytes,
                     std::string& descriptor, int& faceIndex) override;

    // juce::Timer
    void timerCallback() override;

    void refreshTextInputTarget();

    std::unique_ptr<gc::ui::MainView> viewOwner;
    gc::ui::MainView* viewPtr = nullptr;
    std::unique_ptr<gc::Root> root;
    juce::Image frameImage;
    bool frameScheduled = false;
    bool textInputActive = false;
};
} // namespace gc::ui::shell

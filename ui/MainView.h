#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include "Constants.h"
#include "engine/Telemetry.h"
#include "ui/PadGrid.h"
#include "ui/ProgramEditor.h"
#include "ui/Sequencer.h"

namespace gc::ui
{
//==============================================================================
// The seven-tab navigation shell (story 7): the UI framework's navigation
// model, not new navigation. One pane host, the fixed bottom TabBar (seven
// tabs in the locked order Perform, Steps, Mix, Program, Session, Arrange,
// Library — no device adds, renames or reorders) and the TransportStrip
// (always visible, never moves; play/stop, metronome, position, tempo, sample
// rate, active/max voices, the last touch latency and the "Master" output).
//
// Tabs and transport read TELEMETRY ONLY (AD-4): the shells push the frames at
// their tick; nothing here runs a competing clock or acts on a deadline.
//
// The five placeholders are HONEST labels naming their owning story — no fake
// controls, no commands (Mix: story 13; Session: story 14; Arrange: stories
// 15–16; Library: not yet scheduled — story 4 built the core index and
// AssignPane's list is its only current surface). Story 9 replaces the Steps
// placeholder with the shared Sequencer component (CAP-8 + the step velocity
// lane).
//
// Selection (tab, selected pad) is UI-transient: never persisted, never engine
// state (AD-24). The fold transition is responsive resized() only — nothing
// restarts, and the cover-screen transport placement is story 17's refinement.
//
// Both shells host this view (AD-1: the shared component tree owns all pane
// choreography; no shell fork). The view owns its PadGrid, ProgramEditor and
// Sequencer children; the shells wire their listeners through the constructor.
//==============================================================================
class MainView final : public juce::Component
{
public:
    enum class Tab : int { perform = 0, steps, mix, program, session, arrange, library };
    static constexpr int tabCount = 7;
    static constexpr int minInspectorWidth = 860;   // the Perform pane's wide threshold

    static const char* tabName (int index) noexcept
    {
        static const char* names[tabCount] = { "Perform", "Steps", "Mix", "Program", "Session", "Arrange", "Library" };
        return names[index];
    }

    class Listener
    {
    public:
        virtual ~Listener() = default;
        // The transport strip's buttons: explicit target states, wired by the
        // shell's command channel (AD-22).
        virtual void mainViewPlayPressed() = 0;
        virtual void mainViewStopPressed() = 0;
        virtual void mainViewMetronomeSet (bool enabled) = 0;
    };

    // The transport strip's feed — everything comes from telemetry (AD-4),
    // materialised by the shell (strings off-RT only).
    struct TransportState
    {
        std::int64_t playheadSamples = 0;
        int rateHz = (int) gc::core::kDefaultSampleRateHz;
        double tempoBpm = 120.0;
        bool playing = false;
        bool metronome = false;
        int activeVoices = 0;
        int maxVoices = gc::core::kMaxVoices;
        double lastTouchDeltaMs = 0.0;   // the measured capture-to-RT delta (AD-4)
        bool hasTouchDelta = false;
        juce::String refusalText;        // the materialised refusal reason (empty = none)
    };

    MainView (PadGrid::Listener& padListener, ProgramEditor::Listener& editorListener,
              Sequencer::Listener& sequencerListener, Listener& mainListener)
        : listener (mainListener),
          padGrid (padListener),
          programEditor (editorListener),
          sequencer (sequencerListener)
    {
        setOpaque (true);
        addAndMakeVisible (padGrid);
        addAndMakeVisible (programEditor);
        programEditor.setVisible (false);
        addAndMakeVisible (sequencer);
        sequencer.setVisible (false);
    }

    //==========================================================================
    // One-home feeds (message thread; guarded repaints — the 10 Hz tick pushes
    // the same state most ticks, so an unchanged feed repaints nothing).
    //==========================================================================
    void setTransportState (const TransportState& state)
    {
        if (state.playheadSamples == transport.playheadSamples && state.rateHz == transport.rateHz
            && state.tempoBpm == transport.tempoBpm && state.playing == transport.playing
            && state.metronome == transport.metronome && state.activeVoices == transport.activeVoices
            && state.maxVoices == transport.maxVoices && state.lastTouchDeltaMs == transport.lastTouchDeltaMs
            && state.hasTouchDelta == transport.hasTouchDelta && state.refusalText == transport.refusalText)
            return;
        transport = state;
        repaint();
    }

    void setTab (Tab tab)
    {
        if (tabIndex == tab)
            return;
        tabIndex = tab;   // UI-transient: never persisted, never engine state (AD-24)
        layoutPanes();
        repaint();
    }

    [[nodiscard]] Tab getTab() const noexcept { return tabIndex; }

    // The panes the shells wire into (owned here; the children outlive feeds).
    [[nodiscard]] PadGrid& performGrid() noexcept { return padGrid; }
    [[nodiscard]] ProgramEditor& editor() noexcept { return programEditor; }
    [[nodiscard]] Sequencer& stepsPane() noexcept { return sequencer; }   // story 9

    //==========================================================================
    // juce::Component
    //==========================================================================
    void paint (juce::Graphics& g) override;
    void resized() override;

    void mouseDown (const juce::MouseEvent& event) override
    {
        if (! event.mods.isLeftButtonDown())
            return;
        const auto position = event.position.toInt();

        // The transport strip's buttons.
        for (const auto button : { TransportButton::play, TransportButton::stop, TransportButton::metronome })
            if (transportButtonCell (button).contains (position))
            {
                switch (button)
                {
                    case TransportButton::play:
                        listener.mainViewPlayPressed();
                        return;
                    case TransportButton::stop:
                        listener.mainViewStopPressed();
                        return;
                    case TransportButton::metronome:
                    {
                        // The explicit target derives from what this view last
                        // COMMANDED (the loopback-1 discipline the pad mute
                        // and the editor's chips follow) — never from the
                        // possibly-stale rendered telemetry, so a double tap
                        // inside the in-flight window still alternates.
                        const bool enable = ! commandedMetro;
                        listener.mainViewMetronomeSet (enable);
                        commandedMetro = enable;
                        return;
                    }
                }
            }

        // The fixed bottom tab bar.
        for (int t = 0; t < tabCount; ++t)
            if (tabCell (t).contains (position))
            {
                setTab ((Tab) t);
                return;
            }
    }

private:
    enum class TransportButton { play, stop, metronome };

    void layoutPanes()
    {
        auto bounds = getLocalBounds();
        if (bounds.isEmpty())
            return;

        // The pane area above the transport strip and the tab bar; the
        // transport sits above the tabs and never moves (the framework's
        // contract; the cover-screen placement is story 17's refinement).
        auto pane = bounds.withTrimmedBottom (transportH + tabBarH);

        const bool widePerform = getWidth() >= minInspectorWidth;
        if (tabIndex == Tab::perform)
        {
            // Wide: the shared ProgramEditor rides beside the pad grid (the
            // inspector when width allows). Narrow: the pad grid alone — the
            // cover screen reaches the editor through the Program tab (a
            // painted program peek shows under the grid).
            if (widePerform)
            {
                auto editorArea = pane.removeFromRight (juce::jmin (520, pane.getWidth() / 2));
                programEditor.setBounds (editorArea.reduced (4));
                padGrid.setBounds (pane.reduced (4));
            }
            else
            {
                programEditor.setBounds (pane);   // laid out while hidden (first show is positioned)
                // The painted program peek occupies the pane's bottom 22 px —
                // the parent paints it there and the grid stops above it, so
                // the peek is actually visible (it paints the selected pad's
                // reach hint; the cover-screen placement is story 17's).
                padGrid.setBounds (pane.reduced (4).withTrimmedBottom (22));
            }
        }
        else if (tabIndex == Tab::steps)
        {
            sequencer.setBounds (pane.reduced (4));   // story 9: the shared Sequencer pane
        }
        else
        {
            programEditor.setBounds (pane.reduced (4));
            padGrid.setBounds (pane.reduced (4));
        }

        padGrid.setVisible (tabIndex == Tab::perform);
        programEditor.setVisible (tabIndex == Tab::program || (tabIndex == Tab::perform && widePerform));
        sequencer.setVisible (tabIndex == Tab::steps);
    }

    [[nodiscard]] juce::Rectangle<int> tabCell (int index) const
    {
        auto bar = getLocalBounds().removeFromBottom (tabBarH);
        const int cellW = bar.getWidth() / tabCount;
        return bar.removeFromLeft (cellW * (index + 1)).removeFromRight (cellW).reduced (1, 1);
    }

    [[nodiscard]] juce::Rectangle<int> transportButtonCell (TransportButton button) const
    {
        auto cells = getLocalBounds().withTrimmedBottom (tabBarH).removeFromBottom (transportH)
                         .removeFromRight (3 * 72 + 8);
        const int index = button == TransportButton::play ? 0 : button == TransportButton::stop ? 1 : 2;
        return cells.removeFromLeft (72 * (index + 1)).removeFromRight (72).reduced (2, 4);
    }

    static constexpr int transportH = 72;   // two data lines; the buttons clear 44 px
    static constexpr int tabBarH = 48;      // the seven tabs clear 44 dp

    Listener& listener;
    TransportState transport {};
    bool commandedMetro = false;   // the metronome's commanded overlay (loopback-1)
    Tab tabIndex = Tab::perform;   // UI-transient

    PadGrid padGrid;               // the Perform pane
    ProgramEditor programEditor;   // the Program pane (+ the wide inspector)
    Sequencer sequencer;           // story 9: the Steps pane (CAP-8 + the step lane)

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MainView)
};
} // namespace gc::ui

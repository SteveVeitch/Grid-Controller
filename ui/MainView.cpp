#include "ui/MainView.h"

namespace gc::ui
{
using Pad = PadUiColours;

//==============================================================================
// Layout: the pane area fills everything above the transport strip and the
// fixed bottom tab bar; the transport strip and tab bar never move (the
// framework's contract). resized() only — the fold transition reflows
// responsively and nothing restarts.
//==============================================================================
void MainView::resized()
{
    // Story 17 (DG1): the density follows the pane width (a fold transition
    // is a resize — the same content reflows, nothing restarts). Then the
    // panes lay out against the new bounds.
    applyDensityForWidth();
    layoutPanes();
}

//==============================================================================
// Painting: the pane (Perform's pad grid and inspector are child components;
// everything else is painted here), the transport strip (all numbers in the
// mono face — position, latency, budget counts) and the tab bar.
//==============================================================================
void MainView::paint (juce::Graphics& g)
{
    g.fillAll (juce::Colour (Pad::background));

    auto bounds = getLocalBounds();
    auto paneArea = bounds.withTrimmedBottom (transportH + tabBarH);

    // ---- the pane: every tab hosts its shared child (the Steps pane the
    // Sequencer child (story 9), the Library pane the LibraryPane child
    // (story 11), the Mix pane the Mixer child (story 13) and the
    // Session/Arrange panes the SessionGrid/ArrangeTimeline children (story
    // 14) — no placeholder labels left). The narrow Perform pane's painted
    // program peek stays. ----

    // ---- the narrow Perform pane's painted program peek: a reserved 22 px
    // band under the grid (layoutPanes trims the grid above it), painting the
    // editor-reach hint from the parent — the selected pad's summary lives in
    // the editor; the cover-screen placement refinement is story 17's.
    if (tabIndex == Tab::perform && getWidth() < minInspectorWidth)
    {
        const auto peek = paneArea.removeFromBottom (22).reduced (6, 0);
        g.setColour (juce::Colour (Pad::rowStripe));
        g.fillRect (peek);
        g.setColour (juce::Colour (Pad::detailText));
        g.setFont (11.0f);
        g.drawText ("tap a pad, then the Program tab, for the full editor",
                    peek, juce::Justification::centred);
    }

    // ---- story 18 (AD-12/AD-21): the persistent playback-only warning band.
    // One line, full width, the §2 danger token — the UI-framework's "every
    // device" rule (wide and cover both read it; the pane area is trimmed by
    // layoutPanes so nothing overlaps).
    if (transport.playbackOnly)
    {
        const auto band = warningBounds();
        g.setColour (juce::Colour (Pad::dangerRefusal));
        g.fillRect (band);
        g.setColour (juce::Colour (Pad::background));
        g.setFont (juce::Font (juce::FontOptions (12.5f, juce::Font::bold)));
        g.drawText (warningText(), band.reduced (8, 0), juce::Justification::centred);
    }

    // ---- the transport strip (telemetry only, AD-4) ----
    {
        auto strip = bounds.withTrimmedBottom (tabBarH).removeFromBottom (transportH);
        g.setColour (juce::Colour (Pad::paneBackground));
        g.fillRect (strip);

        for (const auto button : { TransportButton::play, TransportButton::stop, TransportButton::record,
                                   TransportButton::quantise, TransportButton::undo, TransportButton::metronome })
        {
            auto cell = transportButtonCell (button);
            juce::uint32 fill = Pad::buttonIdle;
            const char* label = "";
            switch (button)
            {
                case TransportButton::play:
                    fill = transport.playing ? Pad::buttonActive : Pad::buttonIdle;
                    label = "Play";
                    break;
                case TransportButton::stop:
                    fill = ! transport.playing ? Pad::buttonActive : Pad::buttonIdle;
                    label = "Stop";
                    break;
                case TransportButton::record:
                    // Story 10: armed = the Accent amber (an action's active
                    // state); CAPTURING = the §2 Playing teal — reserved
                    // exclusively for RT telemetry (the capture phase is RT
                    // telemetry; AD-4). Story 18: playback-only dims the
                    // affordance (the engine refuses the arm with its reason).
                    fill = transport.playbackOnly ? Pad::buttonIdle
                           : transport.capturePhase == (int) gc::core::engine::CapturePhase::capturing ? Pad::rtTeal
                           : transport.recordArmed ? Pad::tierActive
                                                   : Pad::buttonIdle;
                    label = "Rec";
                    break;
                case TransportButton::quantise:
                    fill = quantiseDrawerOpen ? Pad::buttonActive : Pad::buttonIdle;
                    label = "Q";
                    break;
                case TransportButton::undo:
                    fill = Pad::buttonIdle;
                    label = "Undo";
                    break;
                case TransportButton::metronome:
                    fill = transport.metronome ? Pad::buttonActive : Pad::buttonIdle;
                    label = "Click";
                    break;
            }
            g.setColour (juce::Colour (fill));
            g.fillRect (cell);
            g.setColour (juce::Colour (Pad::text));
            g.setFont (14.0f);
            g.drawText (label, cell, juce::Justification::centred);
        }

        // The data cells (mono face): position, tempo, rate, voices, latency,
        // output, the record/count-in phase readout — the honesty rules'
        // chrome.
        auto data = strip.withTrimmedRight (6 * gc::core::kTransportStripButtonWidth + 8).reduced (8, 0);
        auto line1 = data.removeFromTop (transportH / 2 - 4);
        auto line2 = data;

        // The position: playhead SAMPLES over the stream rate — seconds =
        // samples / rate (the playhead is samples, never ms).
        const double seconds = (double) transport.playheadSamples / (double) juce::jmax (1, transport.rateHz);
        const int wholeSeconds = (int) seconds;
        const int minutes = wholeSeconds / 60;
        const int secs = wholeSeconds % 60;
        const int ms = (int) ((seconds - (double) wholeSeconds) * 1000.0);
        juce::String position (juce::String::formatted ("%02d:%02d.%03d", minutes, secs, ms));
        juce::String tempo (juce::String::formatted ("%.1f BPM", transport.tempoBpm));
        juce::String rate (juce::String::formatted ("%.1fkHz", (double) transport.rateHz / 1000.0));
        juce::String voices (juce::String (transport.activeVoices) + "/" + juce::String (transport.maxVoices) + " voices");
        juce::String latency = transport.playbackOnly
                                   ? juce::String ("BT route")
                                   : transport.hasTouchDelta
                                         ? juce::String::formatted ("touch %.1fms", transport.lastTouchDeltaMs)
                                         : juce::String ("touch --");
        const juce::String output = "Master";
        // Story 10: the record/count-in phase readout (RT telemetry, mono).
        juce::String phase ("REC --");
        if (transport.capturePhase == (int) gc::core::engine::CapturePhase::countIn)
            phase = transport.countInBeat > 0
                        ? juce::String::formatted ("REC count-in %d", transport.countInBeat)
                        : juce::String ("REC armed");
        else if (transport.capturePhase == (int) gc::core::engine::CapturePhase::capturing)
            phase = "REC capture";

        g.setColour (juce::Colour (Pad::text));
        g.setFont (juce::Font (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(), 14.0f, juce::Font::plain)));
        g.drawText (position, line1.removeFromLeft (110), juce::Justification::centredLeft);
        g.drawText (tempo, line1.removeFromLeft (100), juce::Justification::centredLeft);
        g.drawText (rate, line1.removeFromLeft (90), juce::Justification::centredLeft);
        g.drawText (output, line1, juce::Justification::centredRight);

        g.drawText (voices, line2.removeFromLeft (110), juce::Justification::centredLeft);
        g.setColour (juce::Colour (transport.playbackOnly ? Pad::dangerRefusal : Pad::text));
        g.drawText (latency, line2.removeFromLeft (110), juce::Justification::centredLeft);
        g.setColour (juce::Colour (Pad::text));
        g.drawText (phase, line2.removeFromLeft (120), juce::Justification::centredLeft);
        // The refusal readout (the visible reason — stale-but-honest until the
        // next refusal replaces it, matching the story-6 telemetry honesty).
        g.setColour (juce::Colour (Pad::dangerRefusal));
        g.drawText (transport.refusalText, line2, juce::Justification::centredLeft);
    }

    // ---- the Q drawer (story 10): the compact settings row above the
    // transport strip while open — count-in bars, quantise strength, the
    // note-repeat toggle, quantise-now (the same commands the Sequencer card
    // issues). Numbers in the mono face.
    if (quantiseDrawerOpen)
    {
        auto drawer = bounds.withTrimmedBottom (tabBarH + transportH).removeFromBottom (drawerH);
        g.setColour (juce::Colour (Pad::rowStripe));
        g.fillRect (drawer);

        auto paintCell = [&] (const juce::Rectangle<int>& cell, const juce::String& text,
                              juce::uint32 fill, juce::uint32 textColour)
        {
            g.setColour (juce::Colour (fill));
            g.fillRect (cell);
            g.setColour (juce::Colour (textColour));
            g.setFont (juce::Font (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(), 13.0f, juce::Font::plain)));
            g.drawText (text, cell, juce::Justification::centred);
        };
        const int countInValue = drawerDrag == DrawerDrag::countIn ? drawerPreview : transport.countInBars;
        const int strengthValue = drawerDrag == DrawerDrag::strength ? drawerPreview : transport.quantiseStrength;
        paintCell (drawerCountInCell(), juce::String::formatted ("IN %d", countInValue),
                   Pad::buttonIdle, Pad::text);
        paintCell (drawerStrengthCell(), juce::String::formatted ("Q %d%%", strengthValue),
                   Pad::buttonIdle, Pad::text);
        paintCell (drawerRepeatCell(), "REPEAT",
                   transport.noteRepeat ? Pad::tierActive : Pad::buttonIdle, Pad::text);
        paintCell (drawerQuantiseNowCell(), "Q>NOW", Pad::buttonIdle, Pad::tierActive);
    }

    // ---- the fixed bottom tab bar (the locked order and labels) ----
    for (int t = 0; t < tabCount; ++t)
    {
        auto cell = tabCell (t);
        const bool active = (int) tabIndex == t;
        g.setColour (juce::Colour (active ? Pad::buttonActive : Pad::buttonIdle));
        g.fillRect (cell);
        g.setColour (juce::Colour (Pad::text));
        g.setFont (13.0f);
        g.drawText (tabName (t), cell, juce::Justification::centred);
    }
}
} // namespace gc::ui

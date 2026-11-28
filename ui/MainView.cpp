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

    // ---- the pane (the placeholders are honest labels; no fake controls) ----
    if (tabIndex != Tab::perform && tabIndex != Tab::program)
    {
        g.setColour (juce::Colour (Pad::paneBackground));
        g.fillRect (paneArea.reduced (6));
        g.setColour (juce::Colour (Pad::text));
        g.setFont (20.0f);
        const char* owner = nullptr;
        const char* note = nullptr;
        switch (tabIndex)
        {
            case Tab::steps:
                owner = "Steps — owned by story 9";
                note = "the 16-step sequencer and the velocity lane arrive with story 9";
                break;
            case Tab::mix:
                owner = "Mix — owned by story 13";
                note = "the track strips, master, sends and inserts arrive with story 13 (routing too)";
                break;
            case Tab::session:
                owner = "Session — owned by story 14";
                note = "the clip launch grid arrives with story 14";
                break;
            case Tab::arrange:
                owner = "Arrange — owned by stories 15-16";
                note = "the timeline, regions and the Export card arrive with stories 15-16";
                break;
            case Tab::library:
                owner = "Library — not yet scheduled";
                note = "story 4 built the core index; the AssignPane list is its only current surface";
                break;
            default:
                break;
        }
        g.drawText (owner != nullptr ? owner : "", paneArea.reduced (6).removeFromTop (40), juce::Justification::centred);
        if (note != nullptr)
        {
            // The note stacks UNDER the title's 40 px band — the same top-64
            // rectangle trimmed past the title, so the two never overlap.
            g.setColour (juce::Colour (Pad::detailText));
            g.setFont (13.0f);
            g.drawText (note, paneArea.reduced (6).removeFromTop (64).withTrimmedTop (40).removeFromTop (24),
                        juce::Justification::centred);
        }
    }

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

    // ---- the transport strip (telemetry only, AD-4) ----
    {
        auto strip = bounds.withTrimmedBottom (tabBarH).removeFromBottom (transportH);
        g.setColour (juce::Colour (Pad::paneBackground));
        g.fillRect (strip);

        for (const auto button : { TransportButton::play, TransportButton::stop, TransportButton::metronome })
        {
            auto cell = transportButtonCell (button);
            const bool active = button == TransportButton::play ? transport.playing
                                : button == TransportButton::stop ? ! transport.playing
                                : transport.metronome;
            g.setColour (juce::Colour (active ? Pad::buttonActive : Pad::buttonIdle));
            g.fillRect (cell);
            g.setColour (juce::Colour (Pad::text));
            g.setFont (14.0f);
            g.drawText (button == TransportButton::play ? "Play" : button == TransportButton::stop ? "Stop" : "Click",
                        cell, juce::Justification::centred);
        }

        // The data cells (mono face): position, tempo, rate, voices, latency,
        // output — the honesty rules' chrome.
        auto data = strip.withTrimmedRight (3 * 72 + 8).reduced (8, 0);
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
        juce::String latency = transport.hasTouchDelta
                                   ? juce::String::formatted ("touch %.1fms", transport.lastTouchDeltaMs)
                                   : juce::String ("touch --");
        const juce::String output = "Master";

        g.setColour (juce::Colour (Pad::text));
        g.setFont (juce::Font (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(), 14.0f, juce::Font::plain)));
        g.drawText (position, line1.removeFromLeft (110), juce::Justification::centredLeft);
        g.drawText (tempo, line1.removeFromLeft (100), juce::Justification::centredLeft);
        g.drawText (rate, line1.removeFromLeft (90), juce::Justification::centredLeft);
        g.drawText (output, line1, juce::Justification::centredRight);

        g.drawText (voices, line2.removeFromLeft (110), juce::Justification::centredLeft);
        g.drawText (latency, line2.removeFromLeft (110), juce::Justification::centredLeft);
        // The refusal readout (the visible reason — stale-but-honest until the
        // next refusal replaces it, matching the story-6 telemetry honesty).
        g.setColour (juce::Colour (0xffff6f61));
        g.drawText (transport.refusalText, line2, juce::Justification::centredLeft);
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

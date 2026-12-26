#include "ui/MainView.h"
#include "base/String.h"
#include "base/Math.h"
#include "ToolkitTextBridge.h"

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
// The tempo control's public readouts (the headless tests' seams — the same
// geometry the paint and the gestures use).
//==============================================================================
juce::Rectangle<int> MainView::tempoCellBounds() const
{
    return tempoCellBoundsImpl();
}

juce::Rectangle<int> MainView::tempoDrawerCell (int index) const
{
    return tempoDrawerCellImpl (index);
}

//==============================================================================
// Story 28.2 (Epic 1 retro A14): the chrome honesty cells' ONE formatters -
// the exact painted strings (pinned by the headless tests).
//==============================================================================
gc::String MainView::formatOutputRoute (int route, const gc::String& name)
{
    if (route == 2)   // io::OutputRoute::bluetooth
        return name.isNotEmpty() ? gc::String ("BT: ") + name : gc::String ("BT route");
    if (route == 1)   // io::OutputRoute::wired
        return name.isNotEmpty() ? name : gc::String ("wired output");
    return "output unknown";
}

gc::String MainView::formatBufferMs (int bufferFrames, double sampleRateHz)
{
    if (bufferFrames <= 0 || sampleRateHz <= 0.0)
        return "buf --";
    return gc::String::formatted ("buf %.1fms", (double) bufferFrames * 1000.0 / sampleRateHz);
}

gc::String MainView::formatSaveState (int saveState)
{
    switch (saveState)
    {
        case 1: return "READ ONLY";   // project::SaveState::readOnly
        case 2: return "SAVED";       // saved
        case 3: return "AUTOSAVED";   // autosaved
        case 4: return "UNSAVED";     // unsaved
        default: return "--";         // closed (no project open)
    }
}

//==============================================================================
// Story 28.0/28.2: the transport strip's cell rects (the headless measurement
// seam; mirrors the paint computation exactly).
//==============================================================================
MainView::ChromeCells MainView::chromeCells() const
{
    ChromeCells cells;
    auto stripBlock = appBounds().withTrimmedBottom (tabBarH).removeFromBottom (stripBlockHeight());
    cells.statusLine = stripBlock.removeFromTop (statusH);
    auto strip = stripBlock;   // the 72 px row
    auto data = strip.withTrimmedRight (6 * gc::core::kTransportStripButtonWidth + 8);
    const bool tempoWide = getWidth() >= tempoWideMinWidth;
    if (! tempoWide)
        return cells;   // the compact strip paints the status line only
    data.removeFromLeft (tempoCellBoundsImpl().getRight() + 4 - strip.getX());
    data = data.reduced (8, 0);

    cells.line1 = data.removeFromTop (transportH / 2 - 4);
    cells.line2 = data;
    auto l1 = cells.line1;
    l1.removeFromLeft (110);   // position
    l1.removeFromLeft (90);    // rate
    cells.outputCell = l1;
    auto l2 = cells.line2;
    l2.removeFromLeft (110);   // latency
    l2.removeFromLeft (120);   // REC phase
    cells.noticeSlot = l2;
    return cells;
}

//==============================================================================
// Painting: the pane (Perform's pad grid and inspector are child components;
// everything else is painted here), the transport strip (all numbers in the
// mono face — position, latency, budget counts) and the tab bar.
//==============================================================================
void MainView::paint (juce::Graphics& g)
{
    g.fillAll (juce::Colour (Pad::background));

    auto bounds = appBounds();
    auto paneArea = bounds.withTrimmedBottom (stripBlockHeight() + tabBarH);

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
        g.drawText (toolkitText ("tap a pad, then the Program tab, for the full editor"),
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
        g.drawText (toolkitText (warningText()), band.reduced (8, 0), juce::Justification::centred);
    }

    // ---- the transport strip (telemetry only, AD-4) ----
    {
        auto stripBlock = bounds.withTrimmedBottom (tabBarH).removeFromBottom (stripBlockHeight());
        auto strip = stripBlock.withTrimmedTop (statusH);   // the 72 px row: buttons, tempo cell, data
        g.setColour (juce::Colour (Pad::paneBackground));
        g.fillRect (stripBlock);

        // Story 28.2 (Epic 1 retro A14, layout L1): the 24 px status line -
        // position, sample rate, voice count, the output cell and the save
        // state, full width at every width. Data display only (no gesture).
        {
            auto row = stripBlock.removeFromTop (statusH).reduced (8, 0);
            const double statusSeconds = (double) transport.playheadSamples / (double) gc::maxOf (1, transport.rateHz);
            const int statusWhole = (int) statusSeconds;
            const int statusTenths = gc::clamp (0, 9, (int) ((statusSeconds - (double) statusWhole) * 10.0));
            const gc::String statusPosition (gc::String::formatted ("%02d:%02d.%d",
                                                                         statusWhole / 60, statusWhole % 60, statusTenths));
            const gc::String statusRate (gc::String::formatted ("%.1fkHz", (double) transport.rateHz / 1000.0));
            const gc::String statusVoices (gc::String (transport.activeVoices) + "/" + gc::String (transport.maxVoices));
            g.setFont (juce::Font (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(), 12.0f, juce::Font::plain)));
            g.setColour (juce::Colour (Pad::text));
            g.drawText (toolkitText (statusPosition), row.removeFromLeft (62), juce::Justification::centredLeft);
            g.drawText (toolkitText (statusRate), row.removeFromLeft (62), juce::Justification::centredLeft);
            g.drawText (toolkitText (statusVoices), row.removeFromLeft (44), juce::Justification::centredLeft);
            // The output cell: BT route in playback-only mode, otherwise the
            // granted device buffer in ms (ONE buffer, never a latency).
            const bool statusBt = transport.playbackOnly;
            g.setColour (juce::Colour (statusBt ? Pad::dangerRefusal : Pad::text));
            g.drawText (toolkitText (statusBt ? gc::String ("BT route")
                                 : formatBufferMs (transport.bufferFrames, (double) transport.rateHz)),
                        row.removeFromLeft (84), juce::Justification::centredLeft);
            // The save state (the controller's word, right-aligned).
            std::uint32_t saveColour = Pad::text;
            switch (transport.saveState)
            {
                case 1: saveColour = Pad::tierActive; break;     // READ ONLY (amber: a state, not a refusal)
                case 2: saveColour = Pad::text; break;           // SAVED
                case 3: saveColour = Pad::detailText; break;     // AUTOSAVED
                case 4: saveColour = Pad::tierActive; break;     // UNSAVED (amber: a state)
                default: saveColour = Pad::detailText; break;    // "--" (closed)
            }
            g.setColour (juce::Colour (saveColour));
            g.drawFittedText (toolkitText (formatSaveState (transport.saveState)), row, juce::Justification::centredRight, 1, 0.7f);
        }

        for (const auto button : { TransportButton::play, TransportButton::stop, TransportButton::record,
                                   TransportButton::quantise, TransportButton::undo, TransportButton::metronome })
        {
            auto cell = transportButtonCell (button);
            std::uint32_t fill = Pad::buttonIdle;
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
                    fill = isQuantiseDrawerOpen() ? Pad::buttonActive : Pad::buttonIdle;
                    label = "Q";
                    break;
                case TransportButton::undo:
                    fill = Pad::buttonIdle;
                    // Story 29 (Epic 2 W1): the label reads Redo while a hold fires.
                    label = undoHoldFired ? "Redo" : "Undo";
                    break;
                case TransportButton::metronome:
                    fill = transport.metronome ? Pad::buttonActive : Pad::buttonIdle;
                    label = "Click";
                    break;
            }
            g.setColour (juce::Colour (fill));
            g.fillRect (cell);
            if (button == TransportButton::undo)
            {
                // Story 29 (Epic 2 W1): the Undo cell paints its availability
                // (label dimmed with no undo) and the hold hint underneath in
                // 10 px detailText ("hold: Redo", dimmed to 50% alpha with no
                // redo; Pad::text while the hold is active). The 64 px cell
                // shows the hint (>= 48 px tall).
                const bool showHint = cell.getHeight() >= 48;
                auto labelArea = showHint ? cell.withTrimmedBottom (14) : cell;
                const bool labelDim = undoLabelDimmed();
                g.setColour (juce::Colour (labelDim ? Pad::detailText : Pad::text));
                g.setFont (14.0f);
                g.drawText (toolkitText (label), labelArea, juce::Justification::centred);
                if (showHint)
                {
                    const auto hintArea = cell.removeFromBottom (14);
                    const std::uint32_t hintColour = undoHoldFired ? Pad::text : Pad::detailText;
                    g.setColour (juce::Colour (hintColour).withAlpha (transport.redoDepth == 0 ? 0.5f : 1.0f));
                    g.setFont (10.0f);
                    g.drawText (toolkitText ("hold: Redo"), hintArea, juce::Justification::centred);
                }
            }
            else
            {
                g.setColour (juce::Colour (Pad::text));
                g.setFont (14.0f);
                g.drawText (toolkitText (label), cell, juce::Justification::centred);
            }
        }

        // ---- the tempo cell (2026-12-05): a visible 44 dp button; a tap
        // toggles the tempo drawer. The value is the fed doc/telemetry tempo
        // (mono — an engine number), the caption names the control.
        const auto tempoCell = tempoCellBoundsImpl();
        const bool tempoWide = getWidth() >= tempoWideMinWidth;
        {
            g.setColour (juce::Colour (isTempoDrawerOpen() ? Pad::buttonActive : Pad::buttonIdle));
            g.fillRect (tempoCell);
            g.setColour (juce::Colour (Pad::text));
            const gc::String value (gc::String::formatted ("%.1f BPM", (double) transport.tempoMilliBpm / 1000.0));
            if (tempoWide)
            {
                auto v = tempoCell.reduced (4, 4);
                auto caption = v.removeFromBottom (18);
                g.setFont (juce::Font (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(), 15.0f, juce::Font::plain)));
                g.drawText (toolkitText (value), v, juce::Justification::centred);
                g.setColour (juce::Colour (Pad::detailText));
                g.setFont (11.0f);
                g.drawText (toolkitText ("TEMPO"), caption, juce::Justification::centred);
            }
            else
            {
                // Cover width: only the number fits (the unit and caption would
                // clip) — the cell above the value names the control, and the
                // drawer cells are BPM steps.
                g.setFont (juce::Font (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(), 13.0f, juce::Font::plain)));
                g.drawText (toolkitText (gc::String::formatted ("%.1f", (double) transport.tempoMilliBpm / 1000.0)),
                            tempoCell, juce::Justification::centred);
            }
        }

        // The data cells (mono face): position, rate, output route (wide
        // only), latency, the record/count-in phase readout and the message
        // slot - the honesty rules' chrome. Story 28.2: the voice count moved
        // to the status line, giving the message slot its width back (it was
        // 0 px at 748 px before); the compact strip paints the status line
        // only (no separate data lines).
        if (tempoWide)
        {
            auto data = strip.withTrimmedRight (6 * gc::core::kTransportStripButtonWidth + 8);
            data.removeFromLeft (tempoCell.getRight() + 4 - strip.getX());
            data = data.reduced (8, 0);

            // The position: playhead SAMPLES over the stream rate — seconds =
            // samples / rate (the playhead is samples, never ms).
            const double seconds = (double) transport.playheadSamples / (double) gc::maxOf (1, transport.rateHz);
            const int wholeSeconds = (int) seconds;
            const int minutes = wholeSeconds / 60;
            const int secs = wholeSeconds % 60;
            const int ms = (int) ((seconds - (double) wholeSeconds) * 1000.0);
            gc::String position (gc::String::formatted ("%02d:%02d.%03d", minutes, secs, ms));
            gc::String rate (gc::String::formatted ("%.1fkHz", (double) transport.rateHz / 1000.0));
            gc::String latency = transport.playbackOnly
                                       ? gc::String ("BT route")
                                       : transport.hasTouchDelta
                                             ? gc::String::formatted ("touch %.1fms", transport.lastTouchDeltaMs)
                                             : gc::String ("touch --");
            // Story 28.2 (A14): the output route name replaces the hardcoded
            // "Master" - the classified device the app is playing to.
            const gc::String outputName = formatOutputRoute (transport.outputRoute, transport.outputRouteName);
            // Story 10: the record/count-in phase readout (RT telemetry, mono).
            gc::String phase ("REC --");
            if (transport.capturePhase == (int) gc::core::engine::CapturePhase::countIn)
                phase = transport.countInBeat > 0
                            ? gc::String::formatted ("REC count-in %d", transport.countInBeat)
                            : gc::String ("REC armed");
            else if (transport.capturePhase == (int) gc::core::engine::CapturePhase::capturing)
                phase = "REC capture";

            g.setColour (juce::Colour (Pad::text));
            g.setFont (juce::Font (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(), 14.0f, juce::Font::plain)));
            auto line1 = data.removeFromTop (transportH / 2 - 4);
            auto line2 = data;
            g.drawText (toolkitText (position), line1.removeFromLeft (110), juce::Justification::centredLeft);
            g.drawText (toolkitText (rate), line1.removeFromLeft (90), juce::Justification::centredLeft);
            g.setColour (juce::Colour (transport.playbackOnly ? Pad::dangerRefusal
                                  : transport.outputRoute == 0 ? Pad::detailText
                                                               : Pad::text));
            g.drawFittedText (toolkitText (outputName), line1, juce::Justification::centredRight, 1, 0.7f);

            g.setColour (juce::Colour (Pad::text));
            g.setColour (juce::Colour (transport.playbackOnly ? Pad::dangerRefusal : Pad::text));
            g.drawText (toolkitText (latency), line2.removeFromLeft (110), juce::Justification::centredLeft);
            g.setColour (juce::Colour (Pad::text));
            g.drawText (toolkitText (phase), line2.removeFromLeft (120), juce::Justification::centredLeft);
            // The notice (friendly, accent) takes the slot while active; then
            // a pane's refusal reason (story 28.3: the refused note move, shell
            // latched for 3 s); then the engine refusal readout (the visible
            // reason — stale-but-honest until the next refusal replaces it,
            // matching the story-6 telemetry honesty).
            const gc::String message = transport.noticeText.isNotEmpty() ? transport.noticeText
                                        : transport.paneRefusalText.isNotEmpty() ? transport.paneRefusalText
                                                                                 : transport.refusalText;
            if (transport.noticeText.isNotEmpty())
                g.setColour (juce::Colour (Pad::tierActive));
            else
                g.setColour (juce::Colour (Pad::dangerRefusal));
            g.drawFittedText (toolkitText (message), line2, juce::Justification::centredLeft, 1, 0.7f);
        }
    }

    // ---- the strip drawers (one row above the transport strip while open:
    // story 10's Q drawer and the 2026-12-05 tempo drawer — mutually
    // exclusive). Numbers in the mono face.
    if (openDrawer != Drawer::none)
    {
        auto drawer = bounds.withTrimmedBottom (tabBarH + stripBlockHeight()).removeFromBottom (drawerH);
        g.setColour (juce::Colour (Pad::rowStripe));
        g.fillRect (drawer);

        auto paintCell = [&] (const juce::Rectangle<int>& cell, const gc::String& text,
                              std::uint32_t fill, std::uint32_t textColour)
        {
            g.setColour (juce::Colour (fill));
            g.fillRect (cell);
            g.setColour (juce::Colour (textColour));
            g.setFont (juce::Font (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(), 13.0f, juce::Font::plain)));
            g.drawText (toolkitText (text), cell, juce::Justification::centred);
        };

        if (openDrawer == Drawer::quantise)
        {
            const int countInValue = drawerDrag == DrawerDrag::countIn ? drawerPreview : transport.countInBars;
            const int strengthValue = drawerDrag == DrawerDrag::strength ? drawerPreview : transport.quantiseStrength;
            paintCell (drawerCountInCell(), gc::String::formatted ("IN %d", countInValue),
                       Pad::buttonIdle, Pad::text);
            paintCell (drawerStrengthCell(), gc::String::formatted ("Q %d%%", strengthValue),
                       Pad::buttonIdle, Pad::text);
            paintCell (drawerRepeatCell(), "REPEAT",
                       transport.noteRepeat ? Pad::tierActive : Pad::buttonIdle, Pad::text);
            paintCell (drawerQuantiseNowCell(), "Q>NOW", Pad::buttonIdle, Pad::tierActive);
        }
        else
        {
            // The tempo drawer: -10 / -1 / +1 / +10 BPM. A cell at the control's
            // bound in its direction paints dimmed and issues nothing (the core
            // nudge rule is the one home).
            static constexpr int deltas[tempoDrawerCellsCount] = {
                -gc::core::kTempoNudgeCoarseMilliBpm, -gc::core::kTempoNudgeFineMilliBpm,
                gc::core::kTempoNudgeFineMilliBpm, gc::core::kTempoNudgeCoarseMilliBpm
            };
            for (int i = 0; i < tempoDrawerCellsCount; ++i)
            {
                const int base = transport.tempoMilliBpm;
                const bool inert = gc::core::nudgedTempoMilliBpm (base, deltas[i]) == base;
                paintCell (tempoDrawerCell (i), gc::String::formatted ("%+d", deltas[i] / 1000),
                           Pad::buttonIdle, inert ? Pad::detailText : Pad::text);
            }
        }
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
        g.drawText (toolkitText (tabName (t)), cell, juce::Justification::centred);
    }
}
} // namespace gc::ui

#include "ui/LibraryPane.h"

#include <algorithm>

namespace gc::ui
{
using Pad = PadUiColours;

//==============================================================================
LibraryPane::LibraryPane (Listener& listenerIn)
    : listener (listenerIn),
      editor (*this)   // the pane implements the editor's listener
{
    setOpaque (true);
    addAndMakeVisible (editor);
    editor.setVisible (false);

    // The search field: a REAL TextEditor (the soft keyboard rises from it on
    // the touch-only target — a painted cell fed from keyPressed never could),
    // styled from the §2 tokens and wired to the same name filter.
    searchField.setColour (juce::TextEditor::backgroundColourId, juce::Colour (Pad::paneBackground));
    searchField.setColour (juce::TextEditor::outlineColourId, juce::Colour (Pad::rowStripe));
    searchField.setColour (juce::TextEditor::focusedOutlineColourId, juce::Colour (Pad::tierActive));
    searchField.setColour (juce::TextEditor::textColourId, juce::Colour (Pad::text));
    searchField.setColour (juce::TextEditor::highlightColourId, juce::Colour (0x1fffb454));   // the §2 amber's soft bg
    searchField.setFont (juce::FontOptions (14.0f));
    searchField.setTextToShowWhenEmpty ("search the library", juce::Colour (Pad::detailText));
    searchField.onTextChange = [this] { searchTextChanged(); };
    addAndMakeVisible (searchField);
}

//==============================================================================
// The shell's feeds (guarded repaints — the 10 Hz tick pushes the same state
// most ticks).
//==============================================================================
void LibraryPane::setEntries (const std::vector<Row>& rowsIn)
{
    if (rows_ == rowsIn)
        return;
    rows_ = rowsIn;
    rebuildVisibleRows();
    repaint();
}

void LibraryPane::setCaptureFeed (const CaptureFeed& feed)
{
    if (capture_ == feed)
        return;
    capture_ = feed;
    repaint();
}

void LibraryPane::setEditorEntry (const SampleEditor::EntryFeed& feed)
{
    applyEditorFeed (feed);
}

//==============================================================================
// BACK: the pane's back-stack re-point (the previous mint — or, at the stack's
// bottom, closing the editor back to the list). The re-point asks the shell to
// re-feed the previous entry's peaks; the restored handles re-apply when the
// feed lands (the feed itself resets them on the hash change).
//==============================================================================
void LibraryPane::editorBackRequested()
{
    if (backStack_.empty())
    {
        // The chain's bottom: close the editor (back to the list).
        currentEditorHash_ = juce::String();
        editorVisible_ = false;
        editor.setVisible (false);
        editor.setEntry (SampleEditor::EntryFeed {});
        repaint();
        return;
    }

    const BackFrame frame = backStack_.back();
    backStack_.pop_back();
    currentEditorHash_ = frame.hashHex;
    pendingHandles_ = { frame.inFrame, frame.outFrame };
    listener.libraryRowOpened (frame.hashHex);   // the shell re-feeds the peaks for that entry
    repaint();
}

void LibraryPane::applyEditorFeed (const SampleEditor::EntryFeed& feed)
{
    if (! feed.open)
    {
        if (editorVisible_ || ! backStack_.empty() || ! currentEditorHash_.isEmpty())
        {
            editorVisible_ = false;
            currentEditorHash_ = juce::String();
            backStack_.clear();
            editor.setVisible (false);
            repaint();
        }
        return;
    }

    if (feed.hashHex != currentEditorHash_)
    {
        // A NEW entry (a row tap, or a mint's re-point): the previous frame
        // joins the BACK stack (the session's mint chain — AD-24 UI-transient).
        if (! currentEditorHash_.isEmpty())
            backStack_.push_back ({ currentEditorHash_, editor.getInFrame(), editor.getOutFrame() });
        currentEditorHash_ = feed.hashHex;
        editorVisible_ = true;
        editor.setVisible (true);
    }

    editor.setEntry (feed);
    // The audition overlay's ONE home is the pane: every feed pushes it into
    // the editor, so the row's cell and the editor's toggle can never diverge
    // (a setEntry alone would reset the editor's side).
    editor.setAuditioning (auditioningHash_.isNotEmpty() && auditioningHash_ == feed.hashHex);

    // A BACK re-point restores its handles on top of the re-fed entry (the
    // feed reset them on the hash change).
    if (pendingHandles_.has_value() && currentEditorHash_ == feed.hashHex)
    {
        editor.setHandles (pendingHandles_->first, pendingHandles_->second);
        pendingHandles_.reset();
    }
    repaint();
}

//==============================================================================
// The filter: entries whose name contains the query (case-insensitive) — the
// §3 search field's behaviour.
//==============================================================================
void LibraryPane::rebuildVisibleRows()
{
    visibleRows_.clear();
    const juce::String query = searchQuery_.trim();
    for (const auto& entry : rows_)
        if (query.isEmpty() || entry.name.containsIgnoreCase (query))
            visibleRows_.push_back (entry);
}

//==============================================================================
// Gestures: the capture card's record/stop (the commanded overlay — loopback-1;
// a disabled card refuses locally with its visible reason), the row taps
// (audition cell = the toggle; otherwise open), and the touch scroll.
//==============================================================================
void LibraryPane::mouseDown (const juce::MouseEvent& event)
{
    if (editorVisible_)
        return;   // the editor child (a full-pane overlay) owns the gestures

    const auto position = event.position.toInt();

    if (recordCell().contains (position))
    {
        // The tap's target re-syncs from the capture feed's phase (the
        // recorder state the shell pushes — read on the UI thread, no RT
        // lag): capturing → stop; otherwise start. A shell-initiated
        // finalise (the cap, a gate close, an interruption, a poll-flagged
        // stream failure) updates the feed before the next tap, so the
        // target can never desync into a stop-on-idle. The disabled refusal
        // holds for every state but the commit retry (the PCM is kept; the
        // record tap IS the retry).
        if (capture_.phase == CaptureFeed::Phase::disabled && ! capture_.commitRetryPending)
            return;   // the disabled state IS the visible reason — no command is issued
        listener.libraryRecordSet (capture_.phase != CaptureFeed::Phase::capturing);
        return;
    }

    const auto rows = rowsArea();
    if (rows.contains (position))
    {
        for (int row = 0; row < numVisibleRows(); ++row)
        {
            const auto rect = rowRect (row);
            if (! rect.contains (position))
                continue;
            const auto& entry = visibleRows_[(std::size_t) row];
            if (rowAuditionCell (row).contains (position))
            {
                // The audition toggle's overlay lives HERE (loopback-1): the
                // tap derives from what the pane last commanded, never from
                // stale telemetry. The editor's toggle shares the overlay
                // (the pane pushes it into the editor on every feed).
                const bool play = auditioningHash_ != entry.hashHex;
                auditioningHash_ = play ? entry.hashHex : juce::String();
                listener.libraryAuditionSet (entry.hashHex, play);
                repaint();
                return;
            }
            // A row tap: the scroll gesture's candidate (a sub-threshold
            // release opens the row; a real drag scrolls).
            scrollDragging_ = true;
            scrollDragStart_ = event.position;
            scrollDragStartOffset_ = scrollOffset_;
            return;
        }

        // Below the rows: a scroll drag from anywhere in the empty area.
        scrollDragging_ = true;
        scrollDragStart_ = event.position;
        scrollDragStartOffset_ = scrollOffset_;
    }
}

void LibraryPane::mouseDrag (const juce::MouseEvent& event)
{
    if (! scrollDragging_)
        return;
    const int dy = (int) (scrollDragStart_.y - event.position.y);
    scrollOffset_ = scrollDragStartOffset_ + dy;
    const int maxOffset = juce::jmax (0, numVisibleRows() * rowHeight() - rowsArea().getHeight());
    scrollOffset_ = juce::jlimit (0, maxOffset, scrollOffset_);
    repaint();
}

void LibraryPane::mouseUp (const juce::MouseEvent& event)
{
    if (! scrollDragging_)
        return;
    const bool wasATap = scrollDragStart_.getDistanceFrom (event.position) < 8.0f;
    scrollDragging_ = false;

    if (wasATap)
        for (int row = 0; row < numVisibleRows(); ++row)
        {
            const auto rect = rowRect (row);
            if (rect.contains (event.position.toInt()) && ! rowAuditionCell (row).contains (event.position.toInt()))
            {
                listener.libraryRowOpened (visibleRows_[(std::size_t) row].hashHex);
                return;
            }
        }
    repaint();
}

void LibraryPane::mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails& wheel)
{
    if (editorVisible_)
        return;
    const int delta = wheel.deltaY < 0.0f ? 2 : -2;   // rows per wheel notch
    const int maxOffset = juce::jmax (0, numVisibleRows() * rowHeight() - rowsArea().getHeight());
    const int next = juce::jlimit (0, maxOffset, scrollOffset_ + delta);
    if (next == scrollOffset_)
        return;
    scrollOffset_ = next;
    repaint();
}

//==============================================================================
// Painting: the search field, the capture card, and the rows (with the
// recorded-source chip per §3) — the editor child paints over the pane while
// open.
//==============================================================================
void LibraryPane::paint (juce::Graphics& g)
{
    g.fillAll (juce::Colour (Pad::background));

    // (The search field paints itself — the token-styled TextEditor child.)

    // ---- the capture card (the recorder's state — never the engine's) ----
    {
        const auto card = captureCard();
        g.setColour (juce::Colour (Pad::paneBackground));
        g.fillRect (card);
        g.setColour (juce::Colour (Pad::rowStripe));
        g.drawRect (card);

        const auto cell = recordCell();
        const char* recordLabel = "REC";
        juce::uint32 recordFill = Pad::buttonIdle;
        if (capture_.phase == CaptureFeed::Phase::capturing)
        {
            recordLabel = "STOP";
            recordFill = Pad::tierActive;   // the §2 amber: an action's active state (the card reads the recorder, not RT telemetry)
        }
        else if (capture_.phase == CaptureFeed::Phase::disabled)
        {
            recordLabel = "MIC X";
            recordFill = Pad::buttonIdle;
        }
        g.setColour (juce::Colour (recordFill));
        g.fillRect (cell);
        g.setColour (juce::Colour (Pad::text));
        g.setFont (13.0f);
        g.drawText (recordLabel, cell, juce::Justification::centred);

        // The readouts (mono — §2's mono-data rule; the dropped counter and
        // the cap are the numbers the I/O matrix states, never silent).
        auto lines = card.withTrimmedLeft (recordCell().getWidth() + 12).reduced (4, 2);
        auto line1 = lines.removeFromTop (lines.getHeight() / 2 - 2);
        auto line2 = lines;

        g.setFont (juce::Font (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(), 12.0f, juce::Font::plain)));
        juce::String stateLine;
        if (capture_.phase == CaptureFeed::Phase::capturing)
            stateLine = juce::String::formatted ("CAPTURING %02d:%02d / cap %ds",
                                                 (int) capture_.elapsedSeconds / 60, (int) capture_.elapsedSeconds % 60,
                                                 capture_.capSeconds);
        else if (capture_.phase == CaptureFeed::Phase::disabled)
            stateLine = "MIC DISABLED: " + capture_.disabledReason;
        else
            stateLine = juce::String ("MIC READY - record a take (cap ") + juce::String (capture_.capSeconds) + "s)";
        g.setColour (juce::Colour (capture_.phase == CaptureFeed::Phase::disabled ? 0xffff6f61 : Pad::text));
        g.drawText (stateLine, line1, juce::Justification::centredLeft);

        juce::String dataLine;
        if (capture_.phase == CaptureFeed::Phase::capturing || capture_.capturedFrames > 0)
            dataLine = juce::String::formatted ("%lld frames @%gHz %dch - dropped %lld",
                                                (long long) capture_.capturedFrames, capture_.grantedRateHz,
                                                capture_.grantedChannels, (long long) capture_.droppedFrames);
        else
            dataLine = capture_.modeReason;
        g.setColour (juce::Colour (capture_.droppedFrames > 0 ? 0xffff6f61 : Pad::detailText));
        g.drawText (dataLine, line2, juce::Justification::centredLeft);
    }

    // ---- the rows (the §3 inventory: name, mono meta, tags, the audition
    // cell, the recorded-source chip) ----
    const auto rows = rowsArea();
    g.saveState();
    g.reduceClipRegion (rows);
    for (int row = 0; row < numVisibleRows(); ++row)
    {
        const auto rect = rowRect (row);
        if (rect.getBottom() < rows.getY() || rect.getY() > rows.getBottom())
            continue;   // scrolled out of the visible window

        g.setColour (juce::Colour (row % 2 == 0 ? Pad::paneBackground : Pad::rowStripe));
        g.fillRect (rect);
        const auto& entry = visibleRows_[(std::size_t) row];

        // The audition cell (TRIG/STOP — the commanded overlay).
        const auto audition = rowAuditionCell (row);
        const bool auditioning = ! auditioningHash_.isEmpty() && auditioningHash_ == entry.hashHex;
        g.setColour (juce::Colour (auditioning ? Pad::tierActive : Pad::buttonIdle));
        g.fillRect (audition);
        g.setColour (juce::Colour (Pad::text));
        g.setFont (12.0f);
        g.drawText (auditioning ? "STOP" : "TRIG", audition, juce::Justification::centred);

        // The name + the mono meta line (rate/duration), then the tags.
        auto textArea = rect.withTrimmedLeft (rowAuditionCell (row).getWidth())
                            .withTrimmedRight (rowOriginChip (row).getWidth());
        g.setColour (juce::Colour (Pad::text));
        g.setFont (15.0f);
        g.drawText (entry.name, textArea.removeFromTop (textArea.getHeight() / 2).reduced (8, 0),
                    juce::Justification::centredLeft);

        juce::String tags = entry.tags.joinIntoString (", ");
        if (tags.isNotEmpty())
            tags = "  - " + tags;
        g.setFont (juce::Font (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(), 11.0f, juce::Font::plain)));
        g.setColour (juce::Colour (Pad::detailText));
        const double seconds = entry.sampleRate > 0 ? (double) entry.lengthSamples / (double) entry.sampleRate : 0.0;
        g.drawText (juce::String::formatted ("%.1fkHz %ds%s", (double) entry.sampleRate / 1000.0,
                                             (int) (seconds + 0.5), tags),
                    textArea.reduced (8, 0),
                    juce::Justification::centredLeft);

        // The recorded-source chip (§3's marking): the §2 amber outline with
        // the MIC label — an imported entry carries no chip.
        if (entry.recorded)
        {
            const auto chip = rowOriginChip (row);
            g.setColour (juce::Colour (Pad::tierActive));
            g.drawRect (chip);
            g.setFont (11.0f);
            g.drawText ("MIC", chip, juce::Justification::centred);
        }
    }
    g.restoreState();
}
} // namespace gc::ui

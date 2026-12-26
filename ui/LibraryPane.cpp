#include "ui/LibraryPane.h"

#include <algorithm>
#include "base/String.h"
#include "base/StringArray.h"
#include "base/Math.h"
#include "ToolkitTextBridge.h"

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
    searchField.setColour (juce::TextEditor::highlightColourId, juce::Colour (Pad::tierActive).withAlpha ((std::uint8_t) 0x1f));   // the §2 amber's soft bg
    searchField.setFont (juce::FontOptions (14.0f));
    searchField.setTextToShowWhenEmpty ("search the library", juce::Colour (Pad::detailText));
    searchField.onTextChange = [this] { searchTextChanged(); };
    addAndMakeVisible (searchField);

    // Story 16a (D7): the tag editor's add-field — a real TextEditor child,
    // token-styled, visible only while the tag editor overlay is open.
    tagAddField.setColour (juce::TextEditor::backgroundColourId, juce::Colour (Pad::paneBackground));
    tagAddField.setColour (juce::TextEditor::outlineColourId, juce::Colour (Pad::rowStripe));
    tagAddField.setColour (juce::TextEditor::focusedOutlineColourId, juce::Colour (Pad::tierActive));
    tagAddField.setColour (juce::TextEditor::textColourId, juce::Colour (Pad::text));
    tagAddField.setFont (juce::FontOptions (14.0f));
    tagAddField.setTextToShowWhenEmpty ("new tag", juce::Colour (Pad::detailText));
    addAndMakeVisible (tagAddField);
    tagAddField.setVisible (false);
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
    rebuildDistinctTags();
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

void LibraryPane::setImportFeed (const ImportFeed& feed)
{
    if (import_ == feed)
        return;
    import_ = feed;
    repaint();
}

void LibraryPane::setRemovalConfirmation (const gc::String& hashHex, const gc::String& cascadeText)
{
    if (hashHex.isEmpty())
    {
        if (overlay_ == Overlay::removeConfirm)
        {
            overlay_ = Overlay::none;
            overlayHash_ = gc::String();
            overlayCascadeText_ = gc::String();
        }
        repaint();
        return;
    }
    overlayHash_ = hashHex;
    overlayCascadeText_ = cascadeText;
    overlay_ = Overlay::removeConfirm;
    tagAddField.setVisible (false);
    repaint();
}

void LibraryPane::setImportConfirmation (const gc::String& confirmationText)
{
    if (confirmationText.isEmpty())
    {
        if (overlay_ == Overlay::importConfirm)
            overlay_ = Overlay::none;
        overlayImportText_ = gc::String();
        repaint();
        return;
    }
    overlayImportText_ = confirmationText;
    overlay_ = Overlay::importConfirm;
    tagAddField.setVisible (false);
    repaint();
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
        currentEditorHash_ = gc::String();
        editorVisible_ = false;
        editor.setVisible (false);
        searchField.setVisible (true);   // story 37 follow-up: the editor's title band owns the top row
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
            currentEditorHash_ = gc::String();
            backStack_.clear();
            editor.setVisible (false);
            searchField.setVisible (true);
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
        // Story 37 follow-up (cover hands-check): the full-pane editor paints
        // its own title/meta row at the top; the search field would sit on top
        // of it (it is a sibling added after the editor).
        searchField.setVisible (false);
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
// The filter: entries whose name contains the query (case-insensitive) AND,
// when a tag chip is active, whose tag set contains that tag (case-insensitive)
// — the §3 search field's behaviour + story 16a's tag-chip filter (the index's
// search rule).
//==============================================================================
void LibraryPane::rebuildDistinctTags()
{
    distinctTags_.clear();
    for (const auto& row : rows_)
        for (const auto& tag : row.tags)
            if (tag.trim().isNotEmpty() && ! distinctTags_.contains (tag, true))
                distinctTags_.add (tag.trim());

    // The chips' painted widths (label-fit, bounded to the 56..140 cell span).
    chipWidths.clear();
    juce::Font chipFont (juce::FontOptions (12.0f));
    for (const auto& tag : distinctTags_)
        chipWidths.push_back (gc::clamp (56, 140,
                                            juce::GlyphArrangement::getStringWidthInt (chipFont, toolkitText (tag)) + 22));

    // A filter naming a tag that no longer exists (a tag removal through the
    // editor) drops the filter — the list never lies empty on a stale chip.
    if (tagFilter_.isNotEmpty() && ! distinctTags_.contains (tagFilter_, true))
        tagFilter_ = gc::String();
}

void LibraryPane::rebuildVisibleRows()
{
    visibleRows_.clear();
    const gc::String query = searchQuery_.trim();
    for (const auto& entry : rows_)
        if ((query.isEmpty() || entry.name.containsIgnoreCase (query))
            && (tagFilter_.isEmpty() || entry.tags.contains (tagFilter_, true)))
            visibleRows_.push_back (entry);
}

//==============================================================================
// The overlay tap entries (the tests and the mouse path share them).
//==============================================================================
void LibraryPane::tapTagChip (int index)
{
    if (index < 0 || index >= distinctTags_.size())
        return;
    const gc::String tag = distinctTags_[(std::size_t) index];
    tagFilter_ = tagFilter_.equalsIgnoreCase (tag) ? gc::String() : tag;
    rebuildVisibleRows();
    repaint();
}

void LibraryPane::tapOverlayTagRemove (int index)
{
    if (overlay_ != Overlay::tagEditor || index < 0 || index >= overlayTags_.size())
        return;
    // Removing an absent tag is a stated no-op at the index; here the draft
    // simply loses the entry (the DONE commit is the ONE setTags).
    overlayTags_.remove (index);
    repaint();
}

void LibraryPane::tapOverlayTagAdd()
{
    if (overlay_ != Overlay::tagEditor)
        return;
    const auto tag = fromToolkitText (tagAddField.getText()).trim();
    tagAddField.setText (toolkitText (gc::String()), false);
    if (tag.isEmpty() || overlayTags_.contains (tag, true))
        return;   // an empty or duplicate draft tag adds nothing (stated no-op)
    overlayTags_.add (tag);
    repaint();
}

void LibraryPane::tapOverlayDone()
{
    if (overlay_ != Overlay::tagEditor)
        return;
    const gc::String hash = overlayHash_;
    overlay_ = Overlay::none;
    overlayHash_ = gc::String();
    tagAddField.setVisible (false);
    tagAddField.setText (toolkitText (gc::String()), false);
    listener.libraryTagsSet (hash, overlayTags_);
    overlayTags_.clear();
    repaint();
}

void LibraryPane::tapOverlayRemoveEntry()
{
    if (overlay_ != Overlay::tagEditor)
        return;
    const gc::String hash = overlayHash_;
    // The tag editor closes (the removal confirmation — or the direct
    // removal — is the shell's; D9's confirmation names the cascade).
    overlay_ = Overlay::none;
    overlayHash_ = gc::String();
    overlayTags_.clear();
    tagAddField.setVisible (false);
    tagAddField.setText (toolkitText (gc::String()), false);
    listener.libraryRemoveRequested (hash);
    repaint();
}

void LibraryPane::tapOverlayConfirm()
{
    if (overlay_ == Overlay::removeConfirm)
    {
        const gc::String hash = overlayHash_;
        overlay_ = Overlay::none;
        overlayHash_ = gc::String();
        overlayCascadeText_ = gc::String();
        listener.libraryRemoveConfirmed (hash);
        repaint();
    }
    else if (overlay_ == Overlay::importConfirm)
    {
        overlay_ = Overlay::none;
        overlayImportText_ = gc::String();
        listener.libraryImportConfirmed();
        repaint();
    }
    else if (overlay_ == Overlay::resetConfirm)
    {
        // Story 22: the destructive reset is confirmed EXPLICITLY; the shell
        // issues the ONE engine command and shows the result card.
        overlay_ = Overlay::none;
        listener.libraryResetConfirmed();
        repaint();
    }
}

void LibraryPane::tapOverlayCancel()
{
    if (overlay_ == Overlay::removeConfirm)
    {
        overlay_ = Overlay::none;
        overlayHash_ = gc::String();
        overlayCascadeText_ = gc::String();
        listener.libraryRemoveCancelled();
    }
    else if (overlay_ == Overlay::importConfirm)
    {
        overlay_ = Overlay::none;
        overlayImportText_ = gc::String();
        listener.libraryImportCancelled();
    }
    else if (overlay_ == Overlay::tagEditor)
    {
        // The tag editor's CANCEL: the draft is discarded (nothing is set).
        overlay_ = Overlay::none;
        overlayHash_ = gc::String();
        overlayTags_.clear();
        tagAddField.setVisible (false);
        tagAddField.setText (toolkitText (gc::String()), false);
    }
    else if (overlay_ == Overlay::resetConfirm)
    {
        // Story 22: cancel is inert — nothing is issued.
        overlay_ = Overlay::none;
        listener.libraryResetCancelled();
    }
    repaint();
}

//==============================================================================
// Gestures: the import control, the tag chips, the capture card's record/stop
// (the commanded overlay — loopback-1; a disabled card refuses locally with
// its visible reason), the row taps (audition cell = the toggle; TAGS cell =
// the entry's tag editor; otherwise open), and the touch scroll.
//==============================================================================
void LibraryPane::mouseDown (const juce::MouseEvent& event)
{
    if (editorVisible_)
        return;   // the editor child (a full-pane overlay) owns the gestures

    const auto position = event.position.toInt();

    // The overlays (one at a time) own the gestures while open.
    if (overlay_ == Overlay::tagEditor)
    {
        for (int i = 0; i < overlayTagCount(); ++i)
            if (overlayTagRemoveCell (i).contains (position))
            {
                tapOverlayTagRemove (i);
                return;
            }
        if (overlayAddCell().contains (position))
        {
            tapOverlayTagAdd();
            return;
        }
        if (overlayDoneCell().contains (position))
        {
            tapOverlayDone();
            return;
        }
        if (overlayRemoveEntryCell().contains (position))
        {
            tapOverlayRemoveEntry();
            return;
        }
        return;
    }
    if (overlay_ == Overlay::removeConfirm || overlay_ == Overlay::importConfirm
        || overlay_ == Overlay::resetConfirm)
    {
        if (overlayConfirmCell().contains (position))
        {
            tapOverlayConfirm();
            return;
        }
        if (overlayCancelCell().contains (position))
        {
            tapOverlayCancel();
            return;
        }
        return;
    }

    if (manualCell().contains (position))
    {
        // Story 23: the user manual's entry cell (the host owns the overlay).
        listener.libraryManualRequested();
        return;
    }

    if (projectsCell().contains (position))
    {
        // Story 35 (D35-a): the PROJECTS cell asks the host to open the shared
        // project browser (the shell refreshes its list on the same gesture).
        listener.libraryProjectsRequested();
        return;
    }

    if (importCell().contains (position))
    {
        listener.libraryImportRequested();   // D1: the platform picker is the shell's
        return;
    }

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

    // The tag-chip filter row (story 16a, D7).
    if (tagChipsHeight() > 0)
    {
        const auto chips = tagChipsRow();
        if (chips.contains (position))
            for (int i = 0; i < numTagChips(); ++i)
                if (tagChipCell (i).contains (position))
                {
                    tapTagChip (i);
                    return;
                }
    }

    // The import card's CLOSE cell (the done/error card's dismissal).
    if (import_.phase == ImportFeed::Phase::done || import_.phase == ImportFeed::Phase::error)
        if (importCloseCell().contains (position))
        {
            setImportFeed (ImportFeed {});   // back to the honest idle pane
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
                auditioningHash_ = play ? entry.hashHex : gc::String();
                listener.libraryAuditionSet (entry.hashHex, play);
                repaint();
                return;
            }
            if (rowTagCell (row).contains (position))
            {
                // Story 16a (D7): the entry's tag editor opens over the pane.
                overlayHash_ = entry.hashHex;
                overlayTags_ = entry.tags;
                overlay_ = Overlay::tagEditor;
                tagAddField.setVisible (true);
                resized();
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
    const int maxOffset = gc::maxOf (0, numVisibleRows() * rowHeight() - rowsArea().getHeight());
    scrollOffset_ = gc::clamp (0, maxOffset, scrollOffset_);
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
            if (rect.contains (event.position.toInt())
                && ! rowAuditionCell (row).contains (event.position.toInt())
                && ! rowTagCell (row).contains (event.position.toInt()))
            {
                listener.libraryRowOpened (visibleRows_[(std::size_t) row].hashHex);
                return;
            }
        }
    repaint();
}

void LibraryPane::mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails& wheel)
{
    if (editorVisible_ || overlay_ != Overlay::none)
        return;
    const int delta = wheel.deltaY < 0.0f ? 2 : -2;   // rows per wheel notch
    const int maxOffset = gc::maxOf (0, numVisibleRows() * rowHeight() - rowsArea().getHeight());
    const int next = gc::clamp (0, maxOffset, scrollOffset_ + delta);
    if (next == scrollOffset_)
        return;
    scrollOffset_ = next;
    repaint();
}

//==============================================================================
// Painting: the search field, the import control, the tag-chip filter, the
// capture card, the honest states (empty/busy/error) and the rows (with the
// recorded-source chip per §3) — the editor/overlay children paint over the
// pane.
//==============================================================================
void LibraryPane::paint (juce::Graphics& g)
{
    g.fillAll (juce::Colour (Pad::background));

    // (The search field paints itself — the token-styled TextEditor child.)

    // ---- the import control (D1: one control; the shell owns the picker) ----
    {
        const auto cell = importCell();
        g.setColour (juce::Colour (Pad::tierActive));
        g.fillRect (cell);
        g.setColour (juce::Colour (Pad::text));
        g.setFont (13.0f);
        g.drawText (toolkitText ("IMPORT"), cell, juce::Justification::centred);
    }

    // ---- story 23: the user manual's entry cell (idle token only - the cell
    // is not destructive and issues nothing) ----
    {
        const auto cell = manualCell();
        g.setColour (juce::Colour (Pad::buttonIdle));
        g.fillRect (cell);
        g.setColour (juce::Colour (Pad::text));
        g.setFont (juce::Font (juce::FontOptions (18.0f, juce::Font::bold)));
        g.drawText (toolkitText (manualCellText()), cell, juce::Justification::centred);
    }

    // ---- story 22: the RESET PROJECT control (danger token: destructive —
    // ui-framework §2; it always asks in-pane before anything is issued) ----
    {
        const auto cell = projectsCell();
        g.setColour (juce::Colour (Pad::buttonIdle));
        g.fillRect (cell);
        g.setColour (juce::Colour (Pad::text));
        g.setFont (13.0f);
        g.drawFittedText (toolkitText ("PROJECTS"), cell.reduced (2, 0), juce::Justification::centred, 1, 0.7f);
    }

    // ---- the tag-chip filter row (D7): the index's distinct tags; the active
    // chip carries the amber Accent ----
    if (tagChipsHeight() > 0)
    {
        for (int i = 0; i < numTagChips(); ++i)
        {
            const auto cell = tagChipCell (i);
            if (cell.isEmpty())
                break;
            const bool active = tagFilter_.equalsIgnoreCase (distinctTags_[(std::size_t) i]);
            g.setColour (juce::Colour (active ? Pad::tierActive : Pad::rowStripe));
            g.fillRect (cell);
            g.setColour (juce::Colour (Pad::text));
            g.setFont (12.0f);
            g.drawText (toolkitText (distinctTags_[(std::size_t) i]), cell.reduced (6, 0), juce::Justification::centred);
        }
    }

    // ---- the capture card (the recorder's state — never the engine's) ----
    {
        const auto card = captureCard();
        g.setColour (juce::Colour (Pad::paneBackground));
        g.fillRect (card);
        g.setColour (juce::Colour (Pad::rowStripe));
        g.drawRect (card);

        const auto cell = recordCell();
        const char* recordLabel = "REC";
        std::uint32_t recordFill = Pad::buttonIdle;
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
        g.drawText (toolkitText (recordLabel), cell, juce::Justification::centred);

        // The readouts (mono — §2's mono-data rule; the dropped counter and
        // the cap are the numbers the I/O matrix states, never silent).
        auto lines = card.withTrimmedLeft (recordCell().getWidth() + 12).reduced (4, 2);
        auto line1 = lines.removeFromTop (lines.getHeight() / 2 - 2);
        auto line2 = lines;

        g.setFont (juce::Font (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(), 12.0f, juce::Font::plain)));
        gc::String stateLine;
        if (capture_.phase == CaptureFeed::Phase::capturing)
            stateLine = gc::String::formatted ("CAPTURING %02d:%02d / cap %ds",
                                                 (int) capture_.elapsedSeconds / 60, (int) capture_.elapsedSeconds % 60,
                                                 capture_.capSeconds);
        else if (capture_.phase == CaptureFeed::Phase::disabled)
            stateLine = "MIC DISABLED: " + capture_.disabledReason;
        else
            stateLine = gc::String ("MIC READY - record a take (cap ") + gc::String (capture_.capSeconds) + "s)";
        g.setColour (juce::Colour (capture_.phase == CaptureFeed::Phase::disabled ? Pad::dangerRefusal : Pad::text));
        g.drawText (toolkitText (stateLine), line1, juce::Justification::centredLeft);

        gc::String dataLine;
        if (capture_.phase == CaptureFeed::Phase::capturing || capture_.capturedFrames > 0)
            dataLine = gc::String::formatted ("%lld frames @%gHz %dch - dropped %lld",
                                                (long long) capture_.capturedFrames, capture_.grantedRateHz,
                                                capture_.grantedChannels, (long long) capture_.droppedFrames);
        else
            dataLine = capture_.modeReason;
        g.setColour (juce::Colour (capture_.droppedFrames > 0 ? Pad::dangerRefusal : Pad::detailText));
        g.drawText (toolkitText (dataLine), line2, juce::Justification::centredLeft);
    }

    const auto rows = rowsArea();

    // ---- the empty state (only while no import card is showing) ----
    if (import_.phase == ImportFeed::Phase::idle && numVisibleRows() == 0)
    {
        // The empty state (D8): "import a sample" with the import affordance
        // visible above (the IMPORT control is always in the top band).
        g.setColour (juce::Colour (Pad::detailText));
        g.setFont (15.0f);
        g.drawText (toolkitText (rows_.empty() ? "the library is empty - tap IMPORT to add samples"
                                  : "no entries match the search or tag filter"),
                    rows.reduced (8), juce::Justification::centred);
    }

    // The import card is painted AFTER the rows (it overlays them): painting
    // it before let the rows cover its text and CLOSE cell (the hidden-error
    // defect the hands-check found).
    auto paintImportCard = [&]
    {
        if (import_.phase == ImportFeed::Phase::analyzing || import_.phase == ImportFeed::Phase::importing)
        {
            // The busy card: the mono progress numbers (processed/total), the
            // stage, and the last summary line — never a silent stall.
            auto card = importCard();
            g.setColour (juce::Colour (Pad::paneBackground));
            g.fillRect (card);
            g.setColour (juce::Colour (Pad::tierActive));
            g.drawRect (card);
            g.setColour (juce::Colour (Pad::text));
            g.setFont (13.0f);
            g.drawText (toolkitText (import_.busyWhat.isNotEmpty() ? import_.busyWhat : "importing"), card.removeFromTop (28).reduced (8, 0),
                        juce::Justification::centredLeft);
            if (import_.filesTotal > 0)
            {
                g.setFont (juce::Font (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(), 14.0f, juce::Font::plain)));
                g.drawText (toolkitText (gc::String::formatted ("%d / %d files", import_.filesProcessed, import_.filesTotal)),
                            card.removeFromTop (24).reduced (8, 0), juce::Justification::centredLeft);
            }
            for (const auto& line : import_.summaryLines)
            {
                auto lineRect = card.removeFromTop (18).reduced (8, 0);
                if (lineRect.isEmpty())
                    break;
                g.setFont (juce::Font (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(), 11.0f, juce::Font::plain)));
                g.setColour (juce::Colour (Pad::detailText));
                g.drawText (toolkitText (line), lineRect, juce::Justification::centredLeft);
            }
        }
        else if (import_.phase == ImportFeed::Phase::done || import_.phase == ImportFeed::Phase::error)
        {
            // The summary card (done) / the error card (every refusal with its
            // path + stage — D8's per-file list).
            auto card = importCard();
            g.setColour (juce::Colour (Pad::paneBackground));
            g.fillRect (card);
            g.setColour (juce::Colour (import_.phase == ImportFeed::Phase::error ? Pad::dangerRefusal : Pad::tierActive));
            g.drawRect (card);

            const auto closeCell = importCloseCell();
            g.setColour (juce::Colour (Pad::buttonIdle));
            g.fillRect (closeCell);
            g.setColour (juce::Colour (Pad::text));
            g.setFont (12.0f);
            g.drawText (toolkitText ("CLOSE"), closeCell, juce::Justification::centred);

            auto text = card.withTrimmedBottom (closeCell.getHeight() + 4).reduced (8, 2);
            g.setFont (13.0f);
            g.drawText (toolkitText (import_.title.isNotEmpty() ? import_.title
                                                   : (import_.phase == ImportFeed::Phase::error ? "IMPORT REFUSED:" : "IMPORT SUMMARY:")),
                        text.removeFromTop (24).reduced (0, 0), juce::Justification::centredLeft);
            const auto& lines = import_.phase == ImportFeed::Phase::error ? import_.refusalLines : import_.summaryLines;
            g.setFont (juce::Font (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(), 11.0f, juce::Font::plain)));
            for (const auto& line : lines)
            {
                auto lineRect = text.removeFromTop (18);
                if (lineRect.isEmpty())
                    break;
                g.setColour (juce::Colour (Pad::text));
                g.drawText (toolkitText (line), lineRect, juce::Justification::centredLeft);
            }
        }
    };

    // ---- the rows (the §3 inventory: name, mono meta, tags, the audition
    // cell, the TAGS cell, the recorded-source chip) ----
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
        g.drawText (toolkitText (auditioning ? "STOP" : "TRIG"), audition, juce::Justification::centred);

        // The TAGS cell (D7): the entry's tag editor's tap — the count badge
        // (an entry with no tags shows "TAG" anyway).
        const auto tagCell = rowTagCell (row);
        g.setColour (juce::Colour (Pad::buttonIdle));
        g.fillRect (tagCell);
        g.setColour (juce::Colour (Pad::text));
        g.setFont (11.0f);
        g.drawText (toolkitText (entry.tags.isEmpty() ? "TAG" : gc::String ("T") + gc::String (entry.tags.size())),
                    tagCell, juce::Justification::centred);

        // The name + the mono meta line (rate/duration), then the tags.
        auto textArea = rect.withTrimmedLeft (rowAuditionCell (row).getWidth())
                            .withTrimmedRight (rowTagCell (row).getWidth() + rowOriginChip (row).getWidth());
        g.setColour (juce::Colour (Pad::text));
        g.setFont (15.0f);
        g.drawText (toolkitText (entry.name), textArea.removeFromTop (textArea.getHeight() / 2).reduced (8, 0),
                    juce::Justification::centredLeft);

        gc::String tags = entry.tags.joinIntoString (", ");
        if (tags.isNotEmpty())
            tags = "  - " + tags;
        g.setFont (juce::Font (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(), 11.0f, juce::Font::plain)));
        g.setColour (juce::Colour (Pad::detailText));
        const double seconds = entry.sampleRate > 0 ? (double) entry.lengthSamples / (double) entry.sampleRate : 0.0;
        g.drawText (toolkitText (gc::String::formatted ("%.1fkHz %ds", (double) entry.sampleRate / 1000.0,
                                             (int) (seconds + 0.5)) + tags),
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
            g.drawText (toolkitText ("MIC"), chip, juce::Justification::centred);
        }
    }
    g.restoreState();

    // The import card overlays the rows (painted after them so its text and
    // CLOSE cell are never covered by the list).
    if (import_.phase != ImportFeed::Phase::idle)
        paintImportCard();

    // ---- the overlays (one at a time; painted LAST, over everything) ----
    if (overlay_ == Overlay::tagEditor)
    {
        auto area = overlayArea();
        g.setColour (juce::Colour (Pad::paneBackground));
        g.fillRect (area);
        g.setColour (juce::Colour (Pad::rowStripe));
        g.drawRect (area);
        g.setColour (juce::Colour (Pad::text));
        g.setFont (14.0f);
        g.drawText (toolkitText ("TAGS: " + (rows_.empty() ? gc::String() : [&] { for (const auto& r : rows_) if (r.hashHex == overlayHash_) return r.name; return gc::String(); }())),
                    area.removeFromTop (44).reduced (8, 0), juce::Justification::centredLeft);

        for (int i = 0; i < overlayTagCount(); ++i)
        {
            const auto row = overlayTagRow (i);
            if (row.getBottom() > overlayRemoveEntryCell().getY())
                break;
            g.setColour (juce::Colour (i % 2 == 0 ? Pad::rowStripe : Pad::paneBackground));
            g.fillRect (row);
            g.setColour (juce::Colour (Pad::text));
            g.setFont (13.0f);
            g.drawText (toolkitText (overlayTags_[(std::size_t) i]), row.reduced (8, 0), juce::Justification::centredLeft);
            const auto x = overlayTagRemoveCell (i);
            g.setColour (juce::Colour (Pad::dangerRefusal));
            g.fillRect (x);
            g.setColour (juce::Colour (Pad::text));
            g.drawText (toolkitText ("x"), x, juce::Justification::centred);
        }

        const auto addCell = overlayAddCell();
        g.setColour (juce::Colour (Pad::tierActive));
        g.fillRect (addCell);
        g.setColour (juce::Colour (Pad::text));
        g.setFont (13.0f);
        g.drawText (toolkitText ("ADD"), addCell, juce::Justification::centred);
        // (The add-field paints itself — the token-styled TextEditor child.)

        const auto removeCell = overlayRemoveEntryCell();
        g.setColour (juce::Colour (Pad::dangerRefusal));
        g.fillRect (removeCell);
        g.setColour (juce::Colour (Pad::text));
        g.setFont (13.0f);
        g.drawText (toolkitText ("REMOVE ENTRY"), removeCell, juce::Justification::centred);

        const auto doneCell = overlayDoneCell();
        g.setColour (juce::Colour (Pad::tierActive));
        g.fillRect (doneCell);
        g.setColour (juce::Colour (Pad::text));
        g.drawText (toolkitText ("DONE"), doneCell, juce::Justification::centred);
    }
    else if (overlay_ == Overlay::removeConfirm || overlay_ == Overlay::importConfirm
             || overlay_ == Overlay::resetConfirm)
    {
        const bool isReset = overlay_ == Overlay::resetConfirm;
        auto area = overlayArea();
        g.setColour (juce::Colour (Pad::paneBackground));
        g.fillRect (area);
        g.setColour (juce::Colour (Pad::dangerRefusal));
        g.drawRect (area);
        g.setColour (juce::Colour (Pad::text));
        g.setFont (13.0f);
        g.drawText (toolkitText (isReset ? resetTitleText()
                            : (overlay_ == Overlay::removeConfirm ? "REMOVE — the cascade:" : "IMPORT — overwrite?")),
                    overlayConfirmTextCell().removeFromTop (28).reduced (8, 0), juce::Justification::centredLeft);
        if (isReset)
        {
            // Story 22: the reset names what it clears and what it keeps; the
            // body wraps to the overlay's width at any cover width.
            g.setFont (juce::Font (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(), 11.0f, juce::Font::plain)));
            g.drawFittedText (toolkitText (resetBodyText()), overlayConfirmTextCell().withTrimmedTop (32).reduced (8, 0),
                              juce::Justification::topLeft, 8, 1.0f);
        }
        else
        {
            g.setFont (juce::Font (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(), 11.0f, juce::Font::plain)));
            auto text = overlayConfirmTextCell().withTrimmedTop (32);
            for (const auto& line : gc::StringArray::fromLines (
                     overlay_ == Overlay::removeConfirm ? overlayCascadeText_ : overlayImportText_))
            {
                auto lineRect = text.removeFromTop (18);
                if (lineRect.isEmpty())
                    break;
                g.drawText (toolkitText (line.trimEnd()), lineRect, juce::Justification::centredLeft);
            }
        }

        const auto confirm = overlayConfirmCell();
        g.setColour (juce::Colour (isReset ? Pad::dangerRefusal : Pad::tierActive));
        g.fillRect (confirm);
        g.setColour (juce::Colour (isReset ? Pad::background : Pad::text));
        g.setFont (13.0f);
        g.drawText (toolkitText (isReset ? "RESET" : (overlay_ == Overlay::removeConfirm ? "REMOVE" : "PROCEED")),
                    confirm, juce::Justification::centred);

        const auto cancel = overlayCancelCell();
        g.setColour (juce::Colour (Pad::buttonIdle));
        g.fillRect (cancel);
        g.setColour (juce::Colour (Pad::text));
        g.drawText (toolkitText ("CANCEL"), cancel, juce::Justification::centred);
    }
}
} // namespace gc::ui

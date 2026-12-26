#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

#include "Constants.h"
#include "ui/AssignPane.h"   // PadUiColours — the shared tokens (§2)
#include "ui/SampleEditor.h"
#include "base/String.h"
#include "base/StringArray.h"
#include "base/Math.h"
#include "ToolkitTextBridge.h"

namespace gc::ui
{
//==============================================================================
// Story 11 (CAP-3): the Library pane — the shared ui/ tree's seventh tab (AD-1:
// one component, both shells host it; no shell fork), replacing the honest
// placeholder. ui-framework §3's LibraryPane + §1's owner decision: the
// capture flow lives as a capture CARD in this pane — record/stop here, the
// take registers in the library immediately (raw capture), the tapped entry
// opens the SampleEditor (trim/normalise/assign on the same surface).
//
// Story 16a (CAP-2's end-user surface, D7/D8/D9): the pane grows the import
// control (the platform picker opens from the shell), tag-chip editing +
// filtering (set/remove through the entry's tag editor — the index's tags,
// AD-26), the honest states (empty/busy/error with a per-file refusal summary
// and the pack-import summary), and the removal gesture (confirmation naming
// the cascade; the shell applies the ONE RemoveAssetCommand). The capture card
// and the editor stay as story-11/15 built them.
//
// Every state item renders from its ONE named home (AD-24):
//
//   the index rows (names, tags, meta, recorded-origin) — the LIBRARY INDEX
//       (the shell re-reads the core index and feeds it here);
//   the capture card (capturing state, elapsed, dropped count) — the shell's
//       capture RECORDER (never the engine, never persisted);
//   the import feed (busy progress, refusals, the pack summary) — the shell's
//       import FLOW (message/background side, AD-3/AD-27);
//   search text, tag filter, row scroll, the open editor, the tag editor's
//       draft, the BACK stack — UI-TRANSIENT (owned here).
//
// Tokens only (§2/§5): the §2 amber Accent marks the record/active/import
// controls; the RT teal is reserved for RT telemetry; the danger colour
// (#ff6f61) marks refusals. Numbers (elapsed, dropped, rate, duration,
// progress counts) render in the mono face. Rows and controls clear the 44 dp
// target; vertical list scroll only — no horizontal scroll anywhere.
//==============================================================================
class LibraryPane final : public juce::Component
                        , private SampleEditor::Listener
{
public:
    // One index row (the shell's feed shape; the §3 row inventory: name,
    // duration/rate, tags, audition, the recorded-source marking).
    struct Row
    {
        gc::String name;
        gc::String hashHex;
        bool recorded = false;          // origin "capture" — the recorded-source chip
        int sampleRate = 0;
        std::int64_t lengthSamples = 0;  // per channel
        gc::StringArray tags;

        bool operator== (const Row&) const = default;
    };

    // The capture card's feed (the recorder's state — never the engine's).
    struct CaptureFeed
    {
        enum class Phase : int { idle = 0, capturing, disabled };
        Phase phase = Phase::idle;
        gc::String disabledReason;    // the visible refusal naming permission/gate/open stage
        bool commitRetryPending = false;   // the disabled state IS a kept-PCM commit retry — the record tap goes through
        double elapsedSeconds = 0.0;
        std::int64_t capturedFrames = 0;
        std::int64_t droppedFrames = 0;
        int capSeconds = gc::core::kMaxCaptureSeconds;
        double grantedRateHz = 0.0;
        int grantedChannels = 0;
        gc::String modeReason;        // exclusive/shared + why (the honesty rules)

        bool operator== (const CaptureFeed&) const = default;
    };

    // Story 16a (D8): the import feed — the honest busy/error/summary states.
    // The shell drives it off-RT (the pack flow's bounded per-file chunk +
    // progress feed); the busy state's mono numbers are the observable
    // contract.
    struct ImportFeed
    {
        enum class Phase : int { idle = 0, analyzing, importing, done, error };
        Phase phase = Phase::idle;
        int filesProcessed = 0;         // the busy state's processed count (mono)
        int filesTotal = 0;             // the busy state's total (mono)
        gc::StringArray summaryLines; // the pack summary (kits→banks, mapped/unsupported counts, refusals)
        gc::StringArray refusalLines; // the error state's per-file list (path + stage)
        gc::String busyWhat;          // what the busy state is doing ("importing samples" / "analyzing pack")
        gc::String title;             // the card's heading; empty = the import default (epic-1 retro A3: reset cards)

        bool operator== (const ImportFeed&) const = default;
    };

    using Peak = SampleEditor::Peak;

    class Listener
    {
    public:
        virtual ~Listener() = default;
        // The capture card's record/stop tap (the explicit target end-state
        // from the commanded overlay — loopback-1).
        virtual void libraryRecordSet (bool recording) = 0;
        // A row tap (or a BACK re-point): the shell opens/feeds that entry's
        // editor (the peaks read is the shell's, off-RT).
        virtual void libraryRowOpened (const gc::String& hashHex) = 0;
        // The editor's TRIM commit (one mint: a new hash — AD-19).
        virtual void libraryTrimRequested (const gc::String& hashHex, std::int64_t inFrame, std::int64_t outFrame) = 0;
        // The editor's NORMALISE commit (one mint to the fixed −1 dBFS target).
        virtual void libraryNormaliseRequested (const gc::String& hashHex) = 0;
        // The editor's assign gesture (the inverse chooser: pad TARGET). ONE
        // undoable SetPadProgramCommand in the shell (the padGridAssignChosen
        // template).
        virtual void libraryAssignChosen (const gc::String& hashHex, int bank, int pad) = 0;
        // Story 15 (D9/CAP-3's ledgered leg): the chooser's TRACK target — ONE
        // AddRegionCommand in the shell (a region at the playhead's bar,
        // whole-source trim, loop off; the cache mints first).
        virtual void libraryAssignToTrackChosen (const gc::String& hashHex, std::int64_t trackId) = 0;
        // The audition toggle's target state (trigger via the hash-level
        // ingress / stop via stopHashVoices — the shell's side).
        virtual void libraryAuditionSet (const gc::String& hashHex, bool play) = 0;
        //======================================================================
        // Story 16a (D1/D7/D9): the import control, the tag editor and the
        // removal gesture — the shell owns the platform pickers, the index
        // persistence and the ONE commands.
        //======================================================================
        // The import control's tap: the shell opens the platform picker
        // (Windows FileChooser / Android SAF documents — D1).
        virtual void libraryImportRequested() = 0;
        // The import flow's explicit overwrite confirmation (D5: the shell
        // showed the naming confirmation; proceeding is explicit). Defaults:
        // a shell that never asks needs no overrides.
        virtual void libraryImportConfirmed() {}
        virtual void libraryImportCancelled() {}
        // The tag editor's DONE commit (D7): the shell applies the ONE
        // LibraryIndex::setTags and persists the index.
        virtual void libraryTagsSet (const gc::String& hashHex, const gc::StringArray& tags) = 0;
        // The removal gesture (D9): the shell computes the cascade and either
        // shows the confirmation back (setRemovalConfirmation) or — for an
        // un-referenced entry — applies the ONE RemoveAssetCommand directly.
        virtual void libraryRemoveRequested (const gc::String& hashHex) = 0;
        // The removal confirmation's explicit proceed (the cascade is the
        // ONE RemoveAssetCommand in the shell).
        virtual void libraryRemoveConfirmed (const gc::String& hashHex) = 0;
        virtual void libraryRemoveCancelled() {}
        // Story 22 (owner request 2026-12-15): RESET PROJECT confirmed — the
        // shell issues the engine's project-reset command and shows the result.
        // A shell that never offers the control needs no override.
        virtual void libraryResetConfirmed() {}
        virtual void libraryResetCancelled() {}
        // Story 23: the user manual's entry cell (the ? cell left of PROJECTS).
        // The host (MainView) owns the overlay, so the shells never see this
        // callback; the default is a no-op so other listener implementations
        // still compile.
        virtual void libraryManualRequested() {}
        // Story 35 (D35-a): the band's PROJECTS cell opens the shared project
        // browser overlay (owned by MainView; the shell refreshes the list).
        virtual void libraryProjectsRequested() {}
    };

    explicit LibraryPane (Listener& listenerIn);

    //==========================================================================
    // The shell's feeds (message thread; guarded repaints).
    //==========================================================================
    void setEntries (const std::vector<Row>& rowsIn);
    void setCaptureFeed (const CaptureFeed& feed);
    // The open entry's editor feed (peaks included — the shell's readPeaks
    // output). open=false closes the editor (the list shows).
    void setEditorEntry (const SampleEditor::EntryFeed& feed);
    // Story 16a (D8): the import feed (busy/error/summary states).
    void setImportFeed (const ImportFeed& feed);
    // Story 16a (D9): the removal confirmation's feed — the cascade text the
    // shell computed ("this clears pad 3/1 'Kick' and 2 region(s)..."). An
    // empty hash cancels any pending removal overlay.
    void setRemovalConfirmation (const gc::String& hashHex, const gc::String& cascadeText);
    // Story 16a (D5): the pack import's overwrite confirmation feed — the
    // ONE confirmation naming every bank and pad that would be overwritten
    // (with the current pad's sample names). An empty text cancels it.
    void setImportConfirmation (const gc::String& confirmationText);

    // Story 15 (D9): the chooser's track targets (the shells' 8 doc tracks —
    // forwarded to the open editor's chooser).
    void setChooserTracks (const std::vector<std::int64_t>& trackIds, const gc::StringArray& trackNames)
    {
        editor.setChooserTracks (trackIds, trackNames);
    }

    //==========================================================================
    // Queryable state for the headless tests.
    //==========================================================================
    [[nodiscard]] int numVisibleRows() const { return (int) visibleRows_.size(); }
    [[nodiscard]] gc::String visibleRowHash (int row) const
    {
        return row >= 0 && row < (int) visibleRows_.size() ? visibleRows_[(std::size_t) row].hashHex : gc::String();
    }
    [[nodiscard]] bool visibleRowRecorded (int row) const
    {
        return row >= 0 && row < (int) visibleRows_.size() && visibleRows_[(std::size_t) row].recorded;
    }
    [[nodiscard]] const gc::String& searchQuery() const { return searchQuery_; }
    [[nodiscard]] bool editorIsOpen() const { return editorVisible_; }
    [[nodiscard]] bool isAuditioning (const gc::String& hashHex) const { return auditioningHash_ == hashHex && ! auditioningHash_.isEmpty(); }
    [[nodiscard]] std::size_t backStackSize() const { return backStack_.size(); }
    // The editor child (the tests drive its gestures through the pane's
    // hosting — the component IS the surface).
    [[nodiscard]] SampleEditor& sampleEditor() noexcept { return editor; }
    // The search field (the tests drive its real text-change path; the soft
    // keyboard rises from it on the touch-only target).
    [[nodiscard]] juce::TextEditor& searchEditor() noexcept { return searchField; }
    // The search field's text-change entry: the field's onTextChange routes
    // here (that callback rides a command message a peer dispatches), and the
    // headless tests drive it directly after programming the field.
    void searchTextChanged()
    {
        searchQuery_ = fromToolkitText (searchField.getText());
        rebuildVisibleRows();
        repaint();
    }

    // Story 16a queryables (the states' headless seams).
    [[nodiscard]] ImportFeed importFeed() const { return import_; }
    [[nodiscard]] const gc::String& tagFilter() const { return tagFilter_; }
    [[nodiscard]] bool tagEditorIsOpen() const { return overlay_ == Overlay::tagEditor; }
    [[nodiscard]] bool removalConfirmIsOpen() const { return overlay_ == Overlay::removeConfirm; }
    [[nodiscard]] bool importConfirmIsOpen() const { return overlay_ == Overlay::importConfirm; }
    // Story 22: the reset confirmation overlay's state + its exact strings (the
    // headless tests pin the flow and the ASCII-only rule).
    [[nodiscard]] bool resetConfirmIsOpen() const { return overlay_ == Overlay::resetConfirm; }
    [[nodiscard]] static const char* resetTitleText() { return "RESET PROJECT?"; }
    [[nodiscard]] static const char* resetBodyText()
    {
        return "This clears the whole project: pads, patterns, tracks, clips, arrangement, "
               "regions and mixer settings. Undo history is cleared. This cannot be undone. "
               "Your sample library is kept (samples, names and tags).";
    }
    // Story 35: the project screen's RESET cell opens the existing story-22
    // confirmation unchanged (the overlay's cells and listener calls are the
    // same as when the old band cell opened it).
    void showResetConfirm()
    {
        overlay_ = Overlay::resetConfirm;
        repaint();
    }
    [[nodiscard]] const gc::String& overlayHash() const { return overlayHash_; }
    [[nodiscard]] int overlayTagCount() const { return (int) overlayTags_.size(); }
    [[nodiscard]] gc::String overlayTag (int index) const
    {
        return index >= 0 && index < (int) overlayTags_.size() ? overlayTags_[(std::size_t) index] : gc::String();
    }
    [[nodiscard]] int numTagChips() const { return (int) distinctTags_.size(); }
    // The tag editor's add-field (the tests drive its real text-change path).
    [[nodiscard]] juce::TextEditor& tagAddEditor() noexcept { return tagAddField; }
    // The overlay's gesture entries (the headless tests drive the same tap
    // paths the touch surface does).
    void tapOverlayTagRemove (int index);
    void tapOverlayTagAdd();
    void tapOverlayDone();
    void tapOverlayRemoveEntry();
    void tapOverlayConfirm();
    void tapOverlayCancel();
    // The tag-chip filter's tap (index into the distinct-tags list).
    void tapTagChip (int index);

    //==========================================================================
    // Geometry (public so the headless tests can assert the 44 dp floor and
    // drive the gestures by position).
    //==========================================================================
    [[nodiscard]] juce::Rectangle<int> searchCell() const
    {
        // The top band minus the import control; the field itself clears 44 dp.
        return getLocalBounds().removeFromTop (52).removeFromLeft (bandWidthForSearch()).reduced (8, 4);
    }
    // Story 16a (D1): the import control's cell (the platform picker's tap) —
    // 76 px wide in the top band, clearing the ≥ 44 dp touch target.
    [[nodiscard]] juce::Rectangle<int> importCell() const
    {
        return getLocalBounds().removeFromTop (52).removeFromRight (76).reduced (4, 4);
    }
    // Story 35 (D35-a): the PROJECTS control - the 80 px cell immediately
    // left of IMPORT (was RESET, same rect: 72 x 44 after the insets). A tap
    // opens the shared project browser overlay; RESET now lives on that
    // screen and reuses the story-22 confirmation (showResetConfirm).
    [[nodiscard]] juce::Rectangle<int> projectsCell() const
    {
        return getLocalBounds().removeFromTop (52).withTrimmedRight (76).removeFromRight (80).reduced (4, 4);
    }
    // Story 23: the user manual's entry cell - the 56 px band immediately LEFT
    // of PROJECTS (48 x 44 after the insets; no new row, nothing scrolls).
    [[nodiscard]] juce::Rectangle<int> manualCell() const
    {
        return getLocalBounds().removeFromTop (52).withTrimmedRight (156).removeFromRight (56).reduced (4, 4);
    }
    [[nodiscard]] static const char* manualCellText() { return "?"; }
    [[nodiscard]] juce::Rectangle<int> captureCard() const
    {
        return getLocalBounds().withTrimmedTop (52 + tagChipsHeight()).removeFromTop (captureCardHeight()).reduced (8, 2);
    }
    [[nodiscard]] static int captureCardHeight() { return 84; }
    [[nodiscard]] juce::Rectangle<int> recordCell() const
    {
        return captureCard().removeFromLeft (72).reduced (4, 4);   // the capture card's 84-high band: the 76-high cell clears 44 dp
    }
    // The tag-chips filter row (story 16a, D7): visible only when the index
    // carries distinct tags; each chip clears 44 dp.
    [[nodiscard]] int tagChipsHeight() const { return distinctTags_.isEmpty() ? 0 : 48; }   // 48 - the 2+2 inset = the 44 dp floor
    [[nodiscard]] juce::Rectangle<int> tagChipsRow() const
    {
        if (tagChipsHeight() == 0)
            return {};
        return getLocalBounds().withTrimmedTop (52).removeFromTop (tagChipsHeight()).reduced (8, 2);
    }
    [[nodiscard]] juce::Rectangle<int> tagChipCell (int chip) const
    {
        const auto row = tagChipsRow();
        const int w = gc::clamp (56, 140, chipWidths.empty() ? 80 : (chip < (int) chipWidths.size() ? chipWidths[(std::size_t) chip] : 80));
        auto strip = row;
        for (int i = 0; i < chip; ++i)
        {
            const int prev = gc::clamp (56, 140, chipWidths.empty() ? 80 : (i < (int) chipWidths.size() ? chipWidths[(std::size_t) i] : 80));
            strip.removeFromLeft (prev + 6);
        }
        return strip.removeFromLeft (w);
    }
    [[nodiscard]] juce::Rectangle<int> rowsArea() const
    {
        return getLocalBounds().withTrimmedTop (52 + tagChipsHeight() + captureCardHeight() + 4);
    }
    [[nodiscard]] int rowHeight() const { return 56; }
    [[nodiscard]] juce::Rectangle<int> rowRect (int row) const
    {
        const auto area = rowsArea().reduced (8, 0);
        return { area.getX(), area.getY() + row * rowHeight() - scrollOffset_, area.getWidth(), rowHeight() };
    }
    [[nodiscard]] juce::Rectangle<int> rowAuditionCell (int row) const
    {
        return rowRect (row).removeFromLeft (56).reduced (4, 4);
    }
    // Story 16a (D7): the row's TAGS cell (the entry's tag editor's tap) —
    // left of the recorded-source chip, clearing the 44 dp target.
    [[nodiscard]] juce::Rectangle<int> rowTagCell (int row) const
    {
        return rowRect (row).removeFromRight (112).removeFromLeft (52).reduced (2, 4);
    }
    [[nodiscard]] juce::Rectangle<int> rowOriginChip (int row) const
    {
        return rowRect (row).removeFromRight (56).reduced (4, 8);
    }
    // The import card (the busy/error/summary overlay inside the rows area).
    [[nodiscard]] juce::Rectangle<int> importCard() const
    {
        const auto area = rowsArea();
        return { area.getX() + 8, area.getY() + 4, area.getWidth() - 16, gc::minOf (220, area.getHeight() - 8) };
    }
    [[nodiscard]] juce::Rectangle<int> importCloseCell() const
    {
        return importCard().removeFromBottom (52).removeFromLeft (96).reduced (4, 4);
    }

    // The tag editor overlay's geometry (the tests assert the 44 dp floor).
    [[nodiscard]] juce::Rectangle<int> overlayArea() const { return getLocalBounds().reduced (12); }
    [[nodiscard]] juce::Rectangle<int> overlayTagRow (int index) const
    {
        return overlayArea().withTrimmedTop (48)
                   .withTrimmedBottom (52)
                   .removeFromTop (52 + index * 52)
                   .removeFromBottom (52);
    }
    [[nodiscard]] juce::Rectangle<int> overlayTagRemoveCell (int index) const
    {
        return overlayTagRow (index).removeFromRight (56).reduced (4, 4);
    }
    [[nodiscard]] juce::Rectangle<int> overlayAddCell() const
    {
        return overlayArea().withTrimmedTop (48).removeFromTop (52).removeFromLeft (88).reduced (4, 4);   // 52 - 8 = 44 dp
    }
    [[nodiscard]] juce::Rectangle<int> overlayTagAddFieldCell() const
    {
        return overlayArea().withTrimmedTop (48).removeFromTop (52).withTrimmedLeft (92).reduced (4, 4);
    }
    [[nodiscard]] juce::Rectangle<int> overlayRemoveEntryCell() const
    {
        return overlayArea().removeFromBottom (52).removeFromLeft (140).reduced (4, 4);   // 52 - 8 = 44 dp
    }
    [[nodiscard]] juce::Rectangle<int> overlayDoneCell() const
    {
        return overlayArea().removeFromBottom (52).removeFromRight (96).reduced (4, 4);
    }
    // The confirmation overlays' cells (the removal cascade and the import
    // overwrite confirmation — one CONFIRM + one CANCEL pair each).
    [[nodiscard]] juce::Rectangle<int> overlayConfirmTextCell() const
    {
        return overlayArea().withTrimmedBottom (52);
    }
    [[nodiscard]] juce::Rectangle<int> overlayConfirmCell() const
    {
        return overlayArea().removeFromBottom (52).removeFromLeft (140).reduced (4, 4);   // 52 - 8 = 44 dp
    }
    [[nodiscard]] juce::Rectangle<int> overlayCancelCell() const
    {
        return overlayArea().removeFromBottom (52).removeFromRight (140).reduced (4, 4);
    }

    //==========================================================================
    // juce::Component
    //==========================================================================
    void paint (juce::Graphics& g) override;
    void resized() override
    {
        searchField.setBounds (searchCell());   // the token-styled field (the soft keyboard rises from it)
        tagAddField.setBounds (overlayTagAddFieldCell());   // laid out even while hidden (first show is positioned)
        tagAddField.setVisible (overlay_ == Overlay::tagEditor);
        editor.setBounds (getLocalBounds());   // the editor overlays the whole pane while open
    }

    void mouseDown (const juce::MouseEvent& event) override;
    void mouseDrag (const juce::MouseEvent& event) override;
    void mouseUp (const juce::MouseEvent& event) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails& wheel) override;

private:
    // The pane's overlays (one at a time; the editor child outranks them).
    enum class Overlay { none, tagEditor, removeConfirm, importConfirm, resetConfirm };

    void rebuildVisibleRows();
    void applyEditorFeed (const SampleEditor::EntryFeed& feed);
    [[nodiscard]] int bandWidthForSearch() const
    {
        // The search field's band: the top row minus IMPORT (76), PROJECTS (80)
        // and the manual cell's band (56) plus their gaps - the field still
        // clears 120 px at a 355 px window (123 px).
        return gc::maxOf (0, getLocalBounds().getWidth() - 216);
    }
    void rebuildDistinctTags();

    //==========================================================================
    // SampleEditor::Listener — the pane forwards the editor's gestures to the
    // shell with the OPEN entry's hash, and owns the BACK stack (the session's
    // mint chain — AD-24: UI-transient).
    //==========================================================================
    void editorTrimRequested (std::int64_t inFrame, std::int64_t outFrame) override
    {
        if (currentEditorHash_.isNotEmpty())
            listener.libraryTrimRequested (currentEditorHash_, inFrame, outFrame);
    }
    void editorNormaliseRequested() override
    {
        if (currentEditorHash_.isNotEmpty())
            listener.libraryNormaliseRequested (currentEditorHash_);
    }
    void editorBackRequested() override;
    void editorAssignChosen (int bank, int pad) override
    {
        if (currentEditorHash_.isNotEmpty())
            listener.libraryAssignChosen (currentEditorHash_, bank, pad);
    }
    void editorAssignTrackChosen (std::int64_t trackId) override
    {
        // Story 15 (D9): the pane forwards the track target with the OPEN
        // entry's hash (the assign-to-track leg).
        if (currentEditorHash_.isNotEmpty())
            listener.libraryAssignToTrackChosen (currentEditorHash_, trackId);
    }
    void editorAuditionSet (bool play) override
    {
        // The audition overlay's one home is the pane (the row's cell and the
        // editor's toggle share it — loopback-1).
        auditioningHash_ = play && currentEditorHash_.isNotEmpty() ? currentEditorHash_ : gc::String();
        listener.libraryAuditionSet (currentEditorHash_, play);
        repaint();
    }

    Listener& listener;
    std::vector<Row> rows_;
    std::vector<Row> visibleRows_;
    gc::String searchQuery_;           // the filter's mirror (kept in step with searchField)
    juce::TextEditor searchField;        // the token-styled search input (the soft keyboard's host)
    int scrollOffset_ = 0;

    CaptureFeed capture_;
    ImportFeed import_;

    // Story 16a (D7): the tag chips + the tag editor's state (UI-transient).
    gc::StringArray distinctTags_;     // the filter chips' list (rebuilt from the rows)
    gc::String tagFilter_;             // the active chip's tag (empty = no tag filter)
    std::vector<int> chipWidths;         // the chips' painted widths (label-fit)
    Overlay overlay_ = Overlay::none;
    gc::String overlayHash_;           // the tag editor's / removal's entry
    gc::String overlayCascadeText_;    // the removal confirmation's cascade text
    gc::String overlayImportText_;     // the import overwrite confirmation's text
    gc::StringArray overlayTags_;      // the tag editor's working draft (committed on DONE)
    juce::TextEditor tagAddField;        // the tag editor's add-field (the soft keyboard's host)

    // The editor: the pane hosts the SampleEditor child and owns the mint
    // chain's BACK stack (UI-transient, this session only — AD-24).
    SampleEditor editor;
    bool editorVisible_ = false;
    struct BackFrame
    {
        gc::String hashHex;
        std::int64_t inFrame = 0;
        std::int64_t outFrame = 0;
    };
    std::vector<BackFrame> backStack_;
    gc::String currentEditorHash_;
    std::optional<std::pair<std::int64_t, std::int64_t>> pendingHandles_;   // a BACK re-point's restored handles
    gc::String auditioningHash_;       // the commanded audition overlay (loopback-1)

    // The scroll gesture (touch lists): a drag on the rows area scrolls; a tap
    // (below the move threshold) opens the row.
    bool scrollDragging_ = false;
    juce::Point<float> scrollDragStart_;
    int scrollDragStartOffset_ = 0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (LibraryPane)
};
} // namespace gc::ui

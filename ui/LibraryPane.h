#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

#include "Constants.h"
#include "ui/AssignPane.h"   // PadUiColours — the shared tokens (§2)
#include "ui/SampleEditor.h"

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
// Every state item renders from its ONE named home (AD-24):
//
//   the index rows (names, tags, meta, recorded-origin) — the LIBRARY INDEX
//       (the shell re-reads the core index and feeds it here; the pane renders
//       tags read-only — no tag-editing UI exists, a later CAP-2 polish story);
//   the capture card (capturing state, elapsed, dropped count) — the shell's
//       capture RECORDER (never the engine, never persisted);
//   search text, row scroll, the open editor, the BACK stack — UI-TRANSIENT
//       (owned here; the BACK stack is this session's mint chain only).
//
// Tokens only (§2/§5): the §2 amber Accent marks the record/active controls;
// the RT teal is reserved for RT telemetry (the card's capturing readout is
// recorder state, so it uses the amber — §2's rule held). Numbers (elapsed,
// dropped, rate, duration) render in the mono face. Rows and controls clear
// the 44 dp target; vertical list scroll only — no horizontal scroll anywhere.
//==============================================================================
class LibraryPane final : public juce::Component
                        , private SampleEditor::Listener
{
public:
    // One index row (the shell's feed shape; the §3 row inventory: name,
    // duration/rate, tags, audition, the recorded-source marking).
    struct Row
    {
        juce::String name;
        juce::String hashHex;
        bool recorded = false;          // origin "capture" — the recorded-source chip
        int sampleRate = 0;
        std::int64_t lengthSamples = 0;  // per channel
        juce::StringArray tags;

        bool operator== (const Row&) const = default;
    };

    // The capture card's feed (the recorder's state — never the engine's).
    struct CaptureFeed
    {
        enum class Phase : int { idle = 0, capturing, disabled };
        Phase phase = Phase::idle;
        juce::String disabledReason;    // the visible refusal naming permission/gate/open stage
        bool commitRetryPending = false;   // the disabled state IS a kept-PCM commit retry — the record tap goes through
        double elapsedSeconds = 0.0;
        std::int64_t capturedFrames = 0;
        std::int64_t droppedFrames = 0;
        int capSeconds = gc::core::kMaxCaptureSeconds;
        double grantedRateHz = 0.0;
        int grantedChannels = 0;
        juce::String modeReason;        // exclusive/shared + why (the honesty rules)

        bool operator== (const CaptureFeed&) const = default;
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
        virtual void libraryRowOpened (const juce::String& hashHex) = 0;
        // The editor's TRIM commit (one mint: a new hash — AD-19).
        virtual void libraryTrimRequested (const juce::String& hashHex, std::int64_t inFrame, std::int64_t outFrame) = 0;
        // The editor's NORMALISE commit (one mint to the fixed −1 dBFS target).
        virtual void libraryNormaliseRequested (const juce::String& hashHex) = 0;
        // The editor's assign gesture (the inverse chooser: pad TARGET). ONE
        // undoable SetPadProgramCommand in the shell (the padGridAssignChosen
        // template).
        virtual void libraryAssignChosen (const juce::String& hashHex, int bank, int pad) = 0;
        // Story 15 (D9/CAP-3's ledgered leg): the chooser's TRACK target — ONE
        // AddRegionCommand in the shell (a region at the playhead's bar,
        // whole-source trim, loop off; the cache mints first).
        virtual void libraryAssignToTrackChosen (const juce::String& hashHex, std::int64_t trackId) = 0;
        // The audition toggle's target state (trigger via the hash-level
        // ingress / stop via stopHashVoices — the shell's side).
        virtual void libraryAuditionSet (const juce::String& hashHex, bool play) = 0;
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

    // Story 15 (D9): the chooser's track targets (the shells' 8 doc tracks —
    // forwarded to the open editor's chooser).
    void setChooserTracks (const std::vector<std::int64_t>& trackIds, const juce::StringArray& trackNames)
    {
        editor.setChooserTracks (trackIds, trackNames);
    }

    //==========================================================================
    // Queryable state for the headless tests.
    //==========================================================================
    [[nodiscard]] int numVisibleRows() const { return (int) visibleRows_.size(); }
    [[nodiscard]] juce::String visibleRowHash (int row) const
    {
        return row >= 0 && row < (int) visibleRows_.size() ? visibleRows_[(std::size_t) row].hashHex : juce::String();
    }
    [[nodiscard]] bool visibleRowRecorded (int row) const
    {
        return row >= 0 && row < (int) visibleRows_.size() && visibleRows_[(std::size_t) row].recorded;
    }
    [[nodiscard]] const juce::String& searchQuery() const { return searchQuery_; }
    [[nodiscard]] bool editorIsOpen() const { return editorVisible_; }
    [[nodiscard]] bool isAuditioning (const juce::String& hashHex) const { return auditioningHash_ == hashHex && ! auditioningHash_.isEmpty(); }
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
        searchQuery_ = searchField.getText();
        rebuildVisibleRows();
        repaint();
    }

    //==========================================================================
    // Geometry (public so the headless tests can assert the 44 dp floor and
    // drive the gestures by position).
    //==========================================================================
    [[nodiscard]] juce::Rectangle<int> searchCell() const
    {
        // A 52 px band, inset 4 top/bottom: the field itself clears 44 dp.
        return getLocalBounds().removeFromTop (52).reduced (8, 4);
    }
    [[nodiscard]] juce::Rectangle<int> captureCard() const
    {
        return getLocalBounds().withTrimmedTop (52).removeFromTop (captureCardHeight()).reduced (8, 2);
    }
    [[nodiscard]] static int captureCardHeight() { return 84; }
    [[nodiscard]] juce::Rectangle<int> recordCell() const
    {
        return captureCard().removeFromLeft (72).reduced (4, 4);
    }
    [[nodiscard]] juce::Rectangle<int> rowsArea() const
    {
        return getLocalBounds().withTrimmedTop (52 + captureCardHeight() + 4);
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
    [[nodiscard]] juce::Rectangle<int> rowOriginChip (int row) const
    {
        return rowRect (row).removeFromRight (56).reduced (4, 8);
    }

    //==========================================================================
    // juce::Component
    //==========================================================================
    void paint (juce::Graphics& g) override;
    void resized() override
    {
        searchField.setBounds (searchCell());   // the token-styled field (the soft keyboard rises from it)
        editor.setBounds (getLocalBounds());   // the editor overlays the whole pane while open
    }

    void mouseDown (const juce::MouseEvent& event) override;
    void mouseDrag (const juce::MouseEvent& event) override;
    void mouseUp (const juce::MouseEvent& event) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails& wheel) override;

private:
    void rebuildVisibleRows();
    void applyEditorFeed (const SampleEditor::EntryFeed& feed);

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
        auditioningHash_ = play && currentEditorHash_.isNotEmpty() ? currentEditorHash_ : juce::String();
        listener.libraryAuditionSet (currentEditorHash_, play);
        repaint();
    }

    Listener& listener;
    std::vector<Row> rows_;
    std::vector<Row> visibleRows_;
    juce::String searchQuery_;           // the filter's mirror (kept in step with searchField)
    juce::TextEditor searchField;        // the token-styled search input (the soft keyboard's host)
    int scrollOffset_ = 0;

    CaptureFeed capture_;

    // The editor: the pane hosts the SampleEditor child and owns the mint
    // chain's BACK stack (UI-transient, this session only — AD-24).
    SampleEditor editor;
    bool editorVisible_ = false;
    struct BackFrame
    {
        juce::String hashHex;
        std::int64_t inFrame = 0;
        std::int64_t outFrame = 0;
    };
    std::vector<BackFrame> backStack_;
    juce::String currentEditorHash_;
    std::optional<std::pair<std::int64_t, std::int64_t>> pendingHandles_;   // a BACK re-point's restored handles
    juce::String auditioningHash_;       // the commanded audition overlay (loopback-1)

    // The scroll gesture (touch lists): a drag on the rows area scrolls; a tap
    // (below the move threshold) opens the row.
    bool scrollDragging_ = false;
    juce::Point<float> scrollDragStart_;
    int scrollDragStartOffset_ = 0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (LibraryPane)
};
} // namespace gc::ui

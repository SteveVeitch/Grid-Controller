// Headless tests for the shared Library pane + sample editor (story 11): the
// feeds and gestures both shells ride, driven through the components' real
// entry points — no message loop, no peer, no rendering. The rows/search/
// origin-chip feeds, the capture card's record tap and its disabled refusal,
// the editor's commit-once-on-TRIM (and unchanged-commits-nothing, and the
// inverted-bounds refusal), the assign gesture's one command, the audition
// toggle's flip, and the 44 dp geometry floor (ui-framework §5).

#include <doctest/doctest.h>

#include <juce_gui_basics/juce_gui_basics.h>

#include <cmath>
#include <cstdint>
#include <iterator>
#include <vector>

#include "Constants.h"
#include "ui/LibraryPane.h"
#include "ui/SampleEditor.h"
#include "base/String.h"
#include "base/StringArray.h"
#include "base/Time.h"
#include "base/Math.h"
#include "ToolkitTextBridge.h"

namespace
{
// A synthetic left-button mouse event at a component-local position (the
// PadGrid/Sequencer tests' shape).
[[nodiscard]] juce::MouseEvent makeMouseEvent (juce::Component& component, juce::Point<float> position, std::int64_t eventMs,
                                               juce::ModifierKeys mods = juce::ModifierKeys::leftButtonModifier)
{
    auto source = juce::Desktop::getInstance().getMainMouseSource();
    return juce::MouseEvent (source, position, mods, 1.0f,
                             0.0f, 0.0f, 0.0f, 0.0f,
                             &component, &component, gc::ToolkitTime (eventMs), position, gc::ToolkitTime (eventMs), 1, false);
}

// Records what the pane hands its shell — never calls the engine.
struct PaneListener : public gc::ui::LibraryPane::Listener
{
    std::vector<bool> recordSets;
    std::vector<gc::String> rowOpens;
    struct Trim { gc::String hashHex; std::int64_t inFrame; std::int64_t outFrame; };
    std::vector<Trim> trims;
    std::vector<gc::String> normalises;
    struct Assign { gc::String hashHex; int bank; int pad; };
    std::vector<Assign> assigns;
    struct Audition { gc::String hashHex; bool play; };
    std::vector<Audition> auditions;

    void libraryRecordSet (bool recording) override { recordSets.push_back (recording); }
    void libraryRowOpened (const gc::String& hashHex) override { rowOpens.push_back (hashHex); }
    void libraryTrimRequested (const gc::String& hashHex, std::int64_t inFrame, std::int64_t outFrame) override
    {
        trims.push_back ({ hashHex, inFrame, outFrame });
    }
    void libraryNormaliseRequested (const gc::String& hashHex) override { normalises.push_back (hashHex); }
    void libraryAssignChosen (const gc::String& hashHex, int bank, int pad) override
    {
        assigns.push_back ({ hashHex, bank, pad });
    }
    void libraryAuditionSet (const gc::String& hashHex, bool play) override
    {
        auditions.push_back ({ hashHex, play });
    }
    // Story 15 (D9): the chooser's track targets.
    struct TrackAssign { gc::String hashHex; std::int64_t trackId; };
    std::vector<TrackAssign> trackAssigns;
    void libraryAssignToTrackChosen (const gc::String& hashHex, std::int64_t trackId) override
    {
        trackAssigns.push_back ({ hashHex, trackId });
    }

    // Story 16a (D1/D7/D9): the import control, the tag editor and the removal
    // gesture — recorded (the pane surface is the test's subject).
    int importRequests = 0;
    std::vector<std::pair<gc::String, gc::StringArray>> tagSets;
    std::vector<gc::String> removeRequests;
    std::vector<gc::String> removeConfirms;
    void libraryImportRequested() override { ++importRequests; }
    void libraryTagsSet (const gc::String& hashHex, const gc::StringArray& tags) override { tagSets.push_back ({ hashHex, tags }); }
    void libraryRemoveRequested (const gc::String& hashHex) override { removeRequests.push_back (hashHex); }
    void libraryRemoveConfirmed (const gc::String& hashHex) override { removeConfirms.push_back (hashHex); }
};

gc::ui::LibraryPane::Row makeRow (const gc::String& name, const gc::String& hash, bool recorded, int rate, std::int64_t frames)
{
    gc::ui::LibraryPane::Row row;
    row.name = name;
    row.hashHex = hash;
    row.recorded = recorded;
    row.sampleRate = rate;
    row.lengthSamples = frames;
    row.tags = recorded ? gc::StringArray { "take" } : gc::StringArray { "imported" };
    return row;
}

//==============================================================================
// The feeds: rows, search, the recorded-origin chip.
//==============================================================================

TEST_CASE ("the library rows feed, the search filter, and the recorded-origin chip")
{
    PaneListener listener;
    gc::ui::LibraryPane pane (listener);
    pane.setSize (800, 900);

    std::vector<gc::ui::LibraryPane::Row> rows;
    rows.push_back (makeRow ("kick one-shot", gc::String::repeatedString ("a", 64), false, 48000, 24000));
    rows.push_back (makeRow ("Take 1", gc::String::repeatedString ("b", 64), true, 48000, 9600));
    rows.push_back (makeRow ("snare one-shot", gc::String::repeatedString ("c", 64), false, 44100, 12000));
    pane.setEntries (rows);
    CHECK (pane.numVisibleRows() == 3);
    CHECK (pane.visibleRowHash (1) == gc::String::repeatedString ("b", 64));
    CHECK (pane.visibleRowRecorded (1));   // the MIC chip's marking
    CHECK_FALSE (pane.visibleRowRecorded (0));

    // The search filter narrows by name (case-insensitive); clearing restores.
    // The field is a real TextEditor — the tests program it and drive the
    // pane's text-change entry (the onTextChange callback's own body; the
    // command message it rides needs a peer to dispatch).
    pane.searchEditor().setText ("kick", true);
    pane.searchTextChanged();
    CHECK (pane.searchQuery().equalsIgnoreCase ("kick"));
    CHECK (pane.numVisibleRows() == 1);
    CHECK (pane.visibleRowHash (0) == gc::String::repeatedString ("a", 64));

    pane.searchEditor().setText ("", true);
    pane.searchTextChanged();
    CHECK (pane.searchQuery().isEmpty());
    CHECK (pane.numVisibleRows() == 3);

    // The feed guard: the same push repaints nothing (the rows compare equal).
    pane.setEntries (rows);
    CHECK (pane.numVisibleRows() == 3);
}

//==============================================================================
// The capture card: the record tap's target states and the disabled refusal.
//==============================================================================

TEST_CASE ("the capture card: the record tap re-syncs from the feed's phase; the disabled refusal holds except the commit retry")
{
    PaneListener listener;
    gc::ui::LibraryPane pane (listener);
    pane.setSize (800, 900);
    const auto cell = pane.recordCell();

    // The idle feed: the tap commands START.
    gc::ui::LibraryPane::CaptureFeed idle;
    pane.setCaptureFeed (idle);
    pane.mouseDown (makeMouseEvent (pane, cell.getCentre().toFloat(), 1000));
    REQUIRE (listener.recordSets.size() == 1);
    CHECK (listener.recordSets[0]);

    // The shell's capturing feed (the recorder state, pushed by the tick —
    // the UI thread reads it, no RT lag): the next tap commands STOP. The
    // target derives from the FEED, so a shell-initiated finalise (which
    // updates the feed) can never leave the card desynced into a
    // stop-on-idle.
    gc::ui::LibraryPane::CaptureFeed capturing;
    capturing.phase = gc::ui::LibraryPane::CaptureFeed::Phase::capturing;
    pane.setCaptureFeed (capturing);
    pane.mouseDown (makeMouseEvent (pane, cell.getCentre().toFloat(), 1100));
    REQUIRE (listener.recordSets.size() == 2);
    CHECK_FALSE (listener.recordSets[1]);

    // Back to idle: the tap commands start again (the feed is the overlay).
    pane.setCaptureFeed (idle);
    pane.mouseDown (makeMouseEvent (pane, cell.getCentre().toFloat(), 1200));
    REQUIRE (listener.recordSets.size() == 3);
    CHECK (listener.recordSets[2]);

    // The disabled state refuses locally: the visible reason IS the state.
    gc::ui::LibraryPane::CaptureFeed disabled;
    disabled.phase = gc::ui::LibraryPane::CaptureFeed::Phase::disabled;
    disabled.disabledReason = "the mic permission is refused";
    pane.setCaptureFeed (disabled);
    pane.mouseDown (makeMouseEvent (pane, cell.getCentre().toFloat(), 1300));
    CHECK (listener.recordSets.size() == 3);   // unchanged

    // The ONE disabled state whose tap goes through: the kept-PCM commit
    // retry (the retry IS the gesture — the shell consumes it as such).
    disabled.commitRetryPending = true;
    pane.setCaptureFeed (disabled);
    pane.mouseDown (makeMouseEvent (pane, cell.getCentre().toFloat(), 1400));
    REQUIRE (listener.recordSets.size() == 4);
    CHECK (listener.recordSets[3]);
}

//==============================================================================
// The row taps: open + the audition toggle.
//==============================================================================

TEST_CASE ("a row tap opens the entry; the audition cell toggles its target")
{
    PaneListener listener;
    gc::ui::LibraryPane pane (listener);
    pane.setSize (800, 900);

    std::vector<gc::ui::LibraryPane::Row> rows;
    rows.push_back (makeRow ("Take 1", gc::String::repeatedString ("b", 64), true, 48000, 9600));
    pane.setEntries (rows);

    // The audition cell: TRIG then STOP (the overlay flips — loopback-1).
    const auto audition = pane.rowAuditionCell (0);
    pane.mouseDown (makeMouseEvent (pane, audition.getCentre().toFloat(), 1000));
    REQUIRE (listener.auditions.size() == 1);
    CHECK (listener.auditions[0].play);
    CHECK (pane.isAuditioning (gc::String::repeatedString ("b", 64)));
    pane.mouseDown (makeMouseEvent (pane, audition.getCentre().toFloat(), 1100));
    REQUIRE (listener.auditions.size() == 2);
    CHECK_FALSE (listener.auditions[1].play);
    CHECK_FALSE (pane.isAuditioning (gc::String::repeatedString ("b", 64)));

    // A tap on the row's body opens the entry (the shell feeds the editor).
    const auto row = pane.rowRect (0);
    pane.mouseDown (makeMouseEvent (pane, row.getCentre().toFloat(), 1200));
    pane.mouseUp (makeMouseEvent (pane, row.getCentre().toFloat(), 1250));   // the tap gesture (sub-threshold)
    REQUIRE (listener.rowOpens.size() == 1);
    CHECK (listener.rowOpens[0] == gc::String::repeatedString ("b", 64));
}

//==============================================================================
// The editor's mint gestures: commit-once-on-TRIM, unchanged-commits-nothing,
// the inverted-bounds refusal, NORMALISE, the assign gesture, the audition.
//==============================================================================

struct EditorListener final : public gc::ui::SampleEditor::Listener
{
    std::vector<std::pair<std::int64_t, std::int64_t>> trims;
    int normalises = 0;
    int backs = 0;
    std::vector<std::pair<int, int>> assigns;
    std::vector<bool> auditions;

    void editorTrimRequested (std::int64_t inFrame, std::int64_t outFrame) override { trims.push_back ({ inFrame, outFrame }); }
    void editorNormaliseRequested() override { ++normalises; }
    void editorBackRequested() override { ++backs; }
    void editorAssignChosen (int bank, int pad) override { assigns.push_back ({ bank, pad }); }
    void editorAuditionSet (bool play) override { auditions.push_back (play); }
    // Story 15 (D9): the chooser's track targets.
    std::vector<std::int64_t> trackAssigns;
    void editorAssignTrackChosen (std::int64_t trackId) override { trackAssigns.push_back (trackId); }
};

gc::ui::SampleEditor::EntryFeed makeEntryFeed (const char* name)
{
    gc::ui::SampleEditor::EntryFeed feed;
    feed.open = true;
    feed.hashHex = gc::String::repeatedString ("b", 64);
    feed.name = name;
    feed.sampleRate = 48000;
    feed.channels = 1;
    feed.lengthSamples = 9600;
    feed.peaks = std::vector<gc::ui::SampleEditor::Peak> (64, { -0.5f, 0.5f });
    return feed;
}

TEST_CASE ("the editor: an unchanged (full-range) TRIM commits nothing; a dragged range commits once")
{
    EditorListener listener;
    gc::ui::SampleEditor editor (listener);
    editor.setSize (800, 700);
    editor.setEntry (makeEntryFeed ("Take 1"));

    // Full range: nothing to trim — no command, a visible reason.
    const auto trim = editor.trimCell();
    editor.mouseDown (makeMouseEvent (editor, trim.getCentre().toFloat(), 1000));
    CHECK (listener.trims.empty());
    CHECK (editor.lastRefusal().contains ("nothing to trim"));

    // Drag the IN handle to 1/4 of the take (a tap grabs the nearest handle).
    const auto wave = editor.waveBounds();
    const int quarterX = wave.getX() + wave.getWidth() / 4;
    editor.mouseDown (makeMouseEvent (editor, juce::Point<float> ((float) quarterX, (float) wave.getCentreY()), 1100));
    editor.mouseUp (makeMouseEvent (editor, juce::Point<float> ((float) quarterX, (float) wave.getCentreY()), 1150));
    CHECK (editor.getInFrame() == 9600 / 4);
    CHECK (editor.getOutFrame() == 9600);

    // The TRIM tap commits EXACTLY ONCE with the dragged frames.
    editor.mouseDown (makeMouseEvent (editor, trim.getCentre().toFloat(), 1200));
    REQUIRE (listener.trims.size() == 1);
    CHECK (listener.trims[0].first == 9600 / 4);
    CHECK (listener.trims[0].second == 9600);

    // The inverted bounds refuse naming the bounds (no command).
    editor.setHandles (9600 / 2, 9600 / 4);   // in > out
    editor.mouseDown (makeMouseEvent (editor, trim.getCentre().toFloat(), 1300));
    CHECK (listener.trims.size() == 1);
    CHECK (editor.lastRefusal().contains (">="));
    CHECK (editor.lastRefusal().contains ("4800"));   // the in bound, named
}

TEST_CASE ("the editor: NORMALISE, BACK, the assign chooser and the audition toggle commit one gesture each")
{
    EditorListener listener;
    gc::ui::SampleEditor editor (listener);
    editor.setSize (800, 700);
    editor.setEntry (makeEntryFeed ("Take 1"));

    editor.mouseDown (makeMouseEvent (editor, editor.normCell().getCentre().toFloat(), 1000));
    CHECK (listener.normalises == 1);

    editor.mouseDown (makeMouseEvent (editor, editor.backCell().getCentre().toFloat(), 1100));
    CHECK (listener.backs == 1);

    // The audition toggle flips (the commanded overlay).
    editor.mouseDown (makeMouseEvent (editor, editor.auditionCell().getCentre().toFloat(), 1200));
    REQUIRE (listener.auditions.size() == 1);
    CHECK (listener.auditions[0]);
    CHECK (editor.isAuditioning());
    editor.mouseDown (makeMouseEvent (editor, editor.auditionCell().getCentre().toFloat(), 1300));
    REQUIRE (listener.auditions.size() == 2);
    CHECK_FALSE (listener.auditions[1]);

    // The assign chooser: open, pick a bank, tap a pad — ONE command.
    CHECK_FALSE (editor.chooserOpen());
    editor.mouseDown (makeMouseEvent (editor, editor.assignToggleCell().getCentre().toFloat(), 1400));
    CHECK (editor.chooserOpen());
    editor.mouseDown (makeMouseEvent (editor, editor.chooserBankCell (2).getCentre().toFloat(), 1500));
    CHECK (editor.selectedChooserBank() == 2);
    editor.mouseDown (makeMouseEvent (editor, editor.chooserPadCell (2, 5).getCentre().toFloat(), 1600));
    REQUIRE (listener.assigns.size() == 1);
    CHECK (listener.assigns[0].first == 2);
    CHECK (listener.assigns[0].second == 5);
}

//==============================================================================
// The 44 dp geometry floor (ui-framework §2/§5) at the 6.5" cover width.
//==============================================================================

TEST_CASE ("the library pane and the editor clear the 44 dp touch target at every width")
{
    PaneListener listener;
    gc::ui::LibraryPane pane (listener);
    EditorListener editorListener;
    gc::ui::SampleEditor editor (editorListener);

    for (const int width : { 360, 640, 800, 1180 })
    {
        pane.setSize (width, 900);
        CHECK (pane.searchCell().getHeight() >= 44);
        CHECK (pane.recordCell().getHeight() >= 44);
        CHECK (pane.rowHeight() >= 44);
        CHECK (pane.rowAuditionCell (0).getHeight() >= 44);
        CHECK (pane.rowAuditionCell (0).getWidth() >= 44);

        editor.setSize (width, 700);
        CHECK (editor.trimCell().getHeight() >= 44);
        CHECK (editor.normCell().getHeight() >= 44);
        CHECK (editor.backCell().getHeight() >= 44);
        CHECK (editor.auditionCell().getHeight() >= 44);
        CHECK (editor.assignToggleCell().getHeight() >= 44);
        CHECK (editor.chooserBankCell (0).getHeight() >= 44);
        CHECK (editor.chooserBankCell (0).getWidth() >= 44);
        CHECK (editor.chooserPadCell (0, 0).getHeight() >= 44);
        CHECK (editor.chooserPadCell (0, 0).getWidth() >= 44);
    }
}

//==============================================================================
// The pane's BACK chain: the mint chain's stack re-points (the editor feed
// drives the stack; BACK pops it and asks the shell to re-feed).
//==============================================================================

TEST_CASE ("the pane's back stack: a mint's re-feed pushes; BACK re-points at the previous entry")
{
    PaneListener listener;
    gc::ui::LibraryPane pane (listener);
    pane.setSize (800, 900);
    pane.setEntries ({ makeRow ("Take 1", gc::String::repeatedString ("b", 64), true, 48000, 9600) });

    // Open the raw take.
    gc::ui::SampleEditor::EntryFeed raw = makeEntryFeed ("Take 1");
    pane.setEditorEntry (raw);
    CHECK (pane.editorIsOpen());

    // The mint's re-feed (a NEW hash) pushes the raw take onto the stack.
    gc::ui::SampleEditor::EntryFeed mint = makeEntryFeed ("Take 1 (trimmed)");
    mint.hashHex = gc::String::repeatedString ("c", 64);
    mint.lengthSamples = 4800;
    pane.setEditorEntry (mint);
    CHECK (pane.backStackSize() == 1);

    // BACK re-points at the raw take: the shell is asked to re-feed it.
    pane.sampleEditor().mouseDown (makeMouseEvent (pane.sampleEditor(), pane.sampleEditor().backCell().getCentre().toFloat(), 1000));
    REQUIRE (listener.rowOpens.size() == 1);
    CHECK (listener.rowOpens[0] == gc::String::repeatedString ("b", 64));
    CHECK (pane.backStackSize() == 0);

    // The re-feed of the re-pointed entry arrives; the editor keeps showing.
    pane.setEditorEntry (raw);
    CHECK (pane.editorIsOpen());

    // BACK at the stack's bottom closes the editor (back to the list).
    pane.sampleEditor().mouseDown (makeMouseEvent (pane.sampleEditor(), pane.sampleEditor().backCell().getCentre().toFloat(), 1100));
    CHECK_FALSE (pane.editorIsOpen());
}

TEST_CASE ("story 37: the search field hides while the sample editor is open")
{
    PaneListener listener;
    gc::ui::LibraryPane pane (listener);
    pane.setSize (800, 900);
    pane.setEntries ({ makeRow ("Take 1", gc::String::repeatedString ("b", 64), true, 48000, 9600) });
    pane.resized();
    CHECK (pane.searchEditor().isVisible());

    // The editor paints its own title/meta row at the top: the search field
    // (a sibling added after the editor) must hide while it is open.
    pane.setEditorEntry (makeEntryFeed ("Take 1"));
    REQUIRE (pane.editorIsOpen());
    CHECK_FALSE (pane.searchEditor().isVisible());

    // Closing (the stack's bottom BACK) restores the search field.
    pane.sampleEditor().mouseDown (makeMouseEvent (pane.sampleEditor(), pane.sampleEditor().backCell().getCentre().toFloat(), 1200));
    CHECK_FALSE (pane.editorIsOpen());
    CHECK (pane.searchEditor().isVisible());

    // A closed feed also restores it.
    pane.setEditorEntry (makeEntryFeed ("Take 1"));
    REQUIRE (pane.editorIsOpen());
    CHECK_FALSE (pane.searchEditor().isVisible());
    pane.setEditorEntry (gc::ui::SampleEditor::EntryFeed {});
    CHECK_FALSE (pane.editorIsOpen());
    CHECK (pane.searchEditor().isVisible());
}

//==============================================================================
// The audition overlay's ONE home: the row's toggle re-appears in the
// editor's toggle on feed (the pane pushes; a setEntry alone must not reset
// the editor's side into a diverged state).
//==============================================================================

TEST_CASE ("the audition overlay's one home: the row's toggle re-appears in the editor on feed")
{
    PaneListener listener;
    gc::ui::LibraryPane pane (listener);
    pane.setSize (800, 900);
    pane.setEntries ({ makeRow ("Take 1", gc::String::repeatedString ("b", 64), true, 48000, 9600) });

    // The row's toggle sets the pane's overlay (the editor is closed).
    pane.mouseDown (makeMouseEvent (pane, pane.rowAuditionCell (0).getCentre().toFloat(), 1000));
    CHECK (pane.isAuditioning (gc::String::repeatedString ("b", 64)));

    // Opening the entry pushes the overlay into the editor.
    pane.mouseDown (makeMouseEvent (pane, pane.rowRect (0).getCentre().toFloat(), 1100));
    pane.mouseUp (makeMouseEvent (pane, pane.rowRect (0).getCentre().toFloat(), 1150));
    REQUIRE (listener.rowOpens.size() == 1);
    pane.setEditorEntry (makeEntryFeed ("Take 1"));
    CHECK (pane.editorIsOpen());
    CHECK (pane.sampleEditor().isAuditioning());

    // A re-feed re-pushes the SAME overlay (the feed's setEntry resets the
    // editor's side; the pane's push is what keeps one home).
    pane.setEditorEntry (makeEntryFeed ("Take 1"));
    CHECK (pane.sampleEditor().isAuditioning());
}

//==============================================================================
// Story 16a (D1/D7/D8/D9 + the ui-framework §5 floors): the import control,
// the tag-chip filter, the entry's tag editor, the removal confirmation and
// the honest states.
//==============================================================================

TEST_CASE ("story 16a: the import control, the tag chips + filter, the tag editor and the removal gesture")
{
    PaneListener listener;
    gc::ui::LibraryPane pane (listener);
    pane.setSize (800, 900);

    // The import control's tap leaves through the listener (D1: the platform
    // picker is the shell's).
    pane.mouseDown (makeMouseEvent (pane, pane.importCell().getCentre().toFloat(), 1000));
    CHECK (listener.importRequests == 1);

    // The rows (two imported, one captured) — the tag chips list the distinct
    // tags and the filter narrows by tag.
    std::vector<gc::ui::LibraryPane::Row> rows;
    rows.push_back (makeRow ("kick one-shot", gc::String::repeatedString ("a", 64), false, 48000, 24000));
    rows.push_back (makeRow ("Take 1", gc::String::repeatedString ("b", 64), true, 48000, 9600));
    rows.push_back (makeRow ("snare one-shot", gc::String::repeatedString ("c", 64), false, 44100, 12000));
    pane.setEntries (rows);
    REQUIRE (pane.numTagChips() == 2);   // "imported" + "take"

    // A chip tap filters by tag; the same tap clears it (the index's search).
    pane.tapTagChip (0);
    CHECK_FALSE (pane.tagFilter().isEmpty());
    CHECK (pane.numVisibleRows() > 0);
    pane.tapTagChip (0);
    CHECK (pane.tagFilter().isEmpty());
    CHECK (pane.numVisibleRows() == 3);

    // The row's TAGS cell opens the entry's tag editor; removing a draft tag
    // and adding a new one then DONE commits the ONE setTags (D7).
    pane.mouseDown (makeMouseEvent (pane, pane.rowTagCell (0).getCentre().toFloat(), 1100));
    REQUIRE (pane.tagEditorIsOpen());
    REQUIRE (pane.overlayHash() == gc::String::repeatedString ("a", 64));
    const int draftTags = pane.overlayTagCount();
    REQUIRE (draftTags > 0);
    const gc::String removedTag = pane.overlayTag (0);
    pane.tapOverlayTagRemove (0);
    CHECK (pane.overlayTagCount() == draftTags - 1);
    bool stillThere = false;
    for (int i = 0; i < pane.overlayTagCount(); ++i)
        if (pane.overlayTag (i) == removedTag)
            stillThere = true;
    CHECK_FALSE (stillThere);
    pane.tagAddEditor().setText ("snares", false);
    pane.tapOverlayTagAdd();
    CHECK (pane.overlayTag (pane.overlayTagCount() - 1) == "snares");
    // An empty add is a stated no-op; a duplicate adds nothing.
    pane.tagAddEditor().setText ("", false);
    pane.tapOverlayTagAdd();
    CHECK (pane.overlayTagCount() == draftTags);
    pane.tagAddEditor().setText ("snares", false);
    pane.tapOverlayTagAdd();
    CHECK (pane.overlayTagCount() == draftTags);
    pane.tapOverlayDone();
    CHECK_FALSE (pane.tagEditorIsOpen());
    REQUIRE (listener.tagSets.size() == 1);
    CHECK (listener.tagSets[0].first == gc::String::repeatedString ("a", 64));
    CHECK (listener.tagSets[0].second.contains ("snares", true));

    // The entry's REMOVE gesture inside the tag editor leaves through the
    // listener (D9: the shell owns the confirmation / the cascade).
    pane.mouseDown (makeMouseEvent (pane, pane.rowTagCell (0).getCentre().toFloat(), 1120));
    REQUIRE (pane.tagEditorIsOpen());
    pane.tapOverlayRemoveEntry();
    CHECK_FALSE (pane.tagEditorIsOpen());
    REQUIRE (listener.removeRequests.size() == 1);
    CHECK (listener.removeRequests[0] == gc::String::repeatedString ("a", 64));

    // The removal gesture: the confirmation overlay (the cascade text is the
    // shell's feed), CANCEL commits nothing, CONFIRM is the explicit proceed
    // (D9).
    pane.setRemovalConfirmation (gc::String::repeatedString ("a", 64), "this clears pad 0/0 ('kick one-shot')");
    REQUIRE (pane.removalConfirmIsOpen());
    pane.mouseDown (makeMouseEvent (pane, pane.overlayCancelCell().getCentre().toFloat(), 1200));
    CHECK_FALSE (pane.removalConfirmIsOpen());
    pane.setRemovalConfirmation (gc::String::repeatedString ("a", 64), "this clears pad 0/0 ('kick one-shot')");
    pane.mouseDown (makeMouseEvent (pane, pane.overlayConfirmCell().getCentre().toFloat(), 1250));
    REQUIRE (listener.removeConfirms.size() == 1);
    CHECK (listener.removeConfirms[0] == gc::String::repeatedString ("a", 64));

    // The ui-framework §5 floors: the new controls clear the 44 dp touch
    // target (no horizontal scroll anywhere — every overlay cell fits the
    // pane's width).
    CHECK (pane.importCell().getWidth() >= 44);
    CHECK (pane.importCell().getHeight() >= 44);
    CHECK (pane.rowTagCell (0).getWidth() >= 44);
    CHECK (pane.rowTagCell (0).getHeight() >= 44);
    for (int i = 0; i < pane.numTagChips(); ++i)
    {
        CHECK (pane.tagChipCell (i).getHeight() >= 44);
        CHECK (pane.tagChipCell (i).getWidth() >= 44);
    }
    CHECK (pane.overlayTagRemoveCell (0).getWidth() >= 44);
    CHECK (pane.overlayTagRemoveCell (0).getHeight() >= 44);
    CHECK (pane.overlayAddCell().getWidth() >= 44);
    CHECK (pane.overlayAddCell().getHeight() >= 44);
    CHECK (pane.overlayRemoveEntryCell().getWidth() >= 44);
    CHECK (pane.overlayRemoveEntryCell().getHeight() >= 44);
    CHECK (pane.overlayConfirmCell().getWidth() >= 44);
    CHECK (pane.overlayConfirmCell().getHeight() >= 44);
    CHECK (pane.overlayCancelCell().getWidth() >= 44);
    CHECK (pane.overlayCancelCell().getHeight() >= 44);
}

TEST_CASE ("story 16a: the honest states - empty, busy (mono progress), error + the import summary")
{
    PaneListener listener;
    gc::ui::LibraryPane pane (listener);
    pane.setSize (800, 900);

    // The empty state (D8): no blank pane — the import affordance is the
    // message and the IMPORT control is in the top band.
    pane.setEntries ({});
    CHECK (pane.numVisibleRows() == 0);
    CHECK (pane.importCell().getWidth() > 0);

    // The busy state: the mono numbers are the observable contract; a same
    // feed repaints nothing (guarded), a change carries the counts.
    gc::ui::LibraryPane::ImportFeed busy;
    busy.phase = gc::ui::LibraryPane::ImportFeed::Phase::importing;
    busy.busyWhat = "importing samples";
    busy.filesProcessed = 3;
    busy.filesTotal = 12;
    pane.setImportFeed (busy);
    CHECK (pane.importFeed().filesProcessed == 3);
    CHECK (pane.importFeed().filesTotal == 12);
    pane.setImportFeed (busy);   // the guarded feed: unchanged → no-op
    CHECK (pane.importFeed().filesProcessed == 3);

    // Epic-1 retro A3: an optional card heading round-trips through the feed;
    // the default stays empty (the import card's own heading), and a busy feed
    // with no file counters is still accepted (the reset pending card uses it).
    CHECK (pane.importFeed().title.isEmpty());
    gc::ui::LibraryPane::ImportFeed titled;
    titled.phase = gc::ui::LibraryPane::ImportFeed::Phase::importing;
    titled.title = "resetting project";
    titled.busyWhat = "resetting";
    pane.setImportFeed (titled);
    CHECK (pane.importFeed().title == "resetting project");
    CHECK (pane.importFeed().filesTotal == 0);
    CHECK (pane.importFeed() == titled);   // a zero-total busy feed is a legal round-trip

    // The error state: every refused file names its path + stage (D8).
    gc::ui::LibraryPane::ImportFeed error;
    error.phase = gc::ui::LibraryPane::ImportFeed::Phase::error;
    error.refusalLines.add ("Snare One.WAV @ wav import: the decode stage failed");
    error.refusalLines.add ("Hat One.WAV @ kit mapping: the sample is not in the pack's inventory");
    pane.setImportFeed (error);
    CHECK (pane.importFeed().refusalLines.size() == 2);

    // The pack summary (done): kits→banks, mapped/unsupported counts (D4).
    gc::ui::LibraryPane::ImportFeed done;
    done.phase = gc::ui::LibraryPane::ImportFeed::Phase::done;
    done.summaryLines.add ("kits->banks: 2 kit(s) on 3 bank(s); samples: 5 imported, 0 reused");
    done.summaryLines.add ("1x TuneFine cents (the app tunes in whole semitones)");
    pane.setImportFeed (done);
    CHECK (pane.importFeed().summaryLines.size() == 2);

    // The removal confirmation's feed (the cascade text) opens the overlay;
    // an empty hash cancels it.
    pane.setRemovalConfirmation (gc::String::repeatedString ("d", 64), "this clears 1 pad layer(s)");
    CHECK (pane.removalConfirmIsOpen());
    pane.setRemovalConfirmation (gc::String(), gc::String());
    CHECK_FALSE (pane.removalConfirmIsOpen());

    // The import overwrite confirmation (D5) opens its overlay; an empty
    // text cancels it.
    pane.setImportConfirmation ("bank 0 pad 0 ('Kit A'): now 'kick' would be overwritten.");
    CHECK (pane.importConfirmIsOpen());
    pane.setImportConfirmation (gc::String());
    CHECK_FALSE (pane.importConfirmIsOpen());
}
} // namespace

//==============================================================================
// Story 22 (owner request 2026-12-15): the RESET PROJECT control.
//==============================================================================

namespace
{
struct ResetListener final : public PaneListener
{
    int resetConfirms = 0;
    int resetCancels = 0;
    int projectsRequests = 0;
    void libraryResetConfirmed() override { ++resetConfirms; }
    void libraryResetCancelled() override { ++resetCancels; }
    void libraryProjectsRequested() override { ++projectsRequests; }
};
} // namespace

TEST_CASE ("story 35: the band cell reads PROJECTS at the RESET cell's rect and opens the project screen")
{
    for (const int width : { 355, 401, 748 })
    {
        ResetListener listener;
        gc::ui::LibraryPane pane (listener);
        pane.setSize (width, 800);

        const auto projects = pane.projectsCell();
        const auto import = pane.importCell();
        const auto search = pane.searchCell();
        // The old RESET cell's exact rect: 80 px wide right of the manual
        // cell, 72 x 44 after the insets.
        CHECK (projects == juce::Rectangle<int> (width - 152, 4, 72, 44));
        CHECK (projects.getHeight() >= 44);
        CHECK (projects.getWidth() >= 44);
        CHECK (projects.getRight() <= width);
        CHECK (import.getHeight() >= 44);
        CHECK (import.getRight() <= width);
        CHECK (search.getHeight() >= 44);
        CHECK (search.getWidth() >= 120);
        CHECK_FALSE (projects.intersects (import));
        CHECK_FALSE (projects.intersects (search));
        CHECK_FALSE (import.intersects (search));
        CHECK (projects.getY() == import.getY());   // the same 52 px band, no new row

        // A tap asks the host for the project screen - it no longer opens the
        // reset confirmation directly (RESET lives on the project screen).
        pane.mouseDown (makeMouseEvent (pane, projects.toFloat().getCentre(), 1));
        CHECK (listener.projectsRequests == 1);
        CHECK_FALSE (pane.resetConfirmIsOpen());
        CHECK_FALSE (pane.importConfirmIsOpen());
    }
}

//==============================================================================
// Story 23: the Library pane's ? cell opens the shared manual overlay. The
// pane only notifies; MainView decides how/when to open it (the MainView cases
// in PadGridTests.cpp pin the open/close path).
//==============================================================================

namespace
{
struct ManualRequestListener final : public PaneListener
{
    int manualRequests = 0;
    void libraryManualRequested() override { ++manualRequests; }
};
} // namespace

TEST_CASE ("story 23: the ? cell sits left of PROJECTS and a tap asks MainView to open the manual")
{
    for (const int width : { 355, 401, 748 })
    {
        ManualRequestListener listener;
        gc::ui::LibraryPane pane (listener);
        pane.setSize (width, 800);

        const auto manual = pane.manualCell();
        const auto projects = pane.projectsCell();
        const auto import = pane.importCell();
        const auto search = pane.searchCell();
        CHECK (manual.getWidth() >= 48);
        CHECK (manual.getHeight() >= 44);
        CHECK (manual.getRight() <= width);
        CHECK (manual.getY() == import.getY());   // the same 52 px band
        CHECK (manual.getX() < projects.getX());  // immediately left of PROJECTS
        CHECK_FALSE (manual.intersects (projects));
        CHECK_FALSE (manual.intersects (import));
        CHECK_FALSE (manual.intersects (search));
        CHECK (search.getWidth() >= 120);
        CHECK (gc::String (gc::ui::LibraryPane::manualCellText()) == "?");

        // An idle tap only notifies - no confirmation overlay, no second pane.
        pane.mouseDown (makeMouseEvent (pane, manual.toFloat().getCentre(), 1));
        CHECK (listener.manualRequests == 1);
        CHECK_FALSE (pane.resetConfirmIsOpen());
        CHECK_FALSE (pane.importConfirmIsOpen());
        CHECK_FALSE (pane.removalConfirmIsOpen());
    }
}

TEST_CASE ("story 22: the reset confirmation asks in-pane; only the explicit confirm reaches the shell and cancel is inert")
{
    ResetListener listener;
    gc::ui::LibraryPane pane (listener);
    pane.setSize (401, 800);

    // The project screen opens the existing confirmation without issuing
    // anything (showResetConfirm is the one entry point).
    pane.showResetConfirm();
    CHECK (pane.resetConfirmIsOpen());
    CHECK (listener.resetConfirms == 0);
    CHECK (listener.resetCancels == 0);

    // A tap outside both overlay cells keeps the overlay open and issues nothing.
    pane.mouseDown (makeMouseEvent (pane, pane.overlayArea().getCentre().toFloat(), 2));
    CHECK (pane.resetConfirmIsOpen());
    CHECK (listener.resetConfirms == 0);

    // CANCEL closes it and reports the cancellation (still nothing issued).
    pane.mouseDown (makeMouseEvent (pane, pane.overlayCancelCell().toFloat().getCentre(), 3));
    CHECK_FALSE (pane.resetConfirmIsOpen());
    CHECK (listener.resetConfirms == 0);
    CHECK (listener.resetCancels == 1);

    // Re-open and confirm: exactly one reset, the overlay closes.
    pane.showResetConfirm();
    REQUIRE (pane.resetConfirmIsOpen());
    pane.mouseDown (makeMouseEvent (pane, pane.overlayConfirmCell().toFloat().getCentre(), 5));
    CHECK_FALSE (pane.resetConfirmIsOpen());
    CHECK (listener.resetConfirms == 1);
    CHECK (listener.resetCancels == 1);

    // The confirm and cancel cells clear the 44 dp floor.
    CHECK (pane.overlayConfirmCell().getHeight() >= 44);
    CHECK (pane.overlayCancelCell().getHeight() >= 44);
}

TEST_CASE ("story 35: the reset confirmation still opens from the project screen")
{
    ResetListener listener;
    gc::ui::LibraryPane pane (listener);
    pane.setSize (401, 800);

    // The project screen's RESET action routes to libraryPane.showResetConfirm
    // (MainView closes the overlay first). The confirmation is the existing
    // story-22 card and its confirm still reaches the shell's reset command.
    pane.showResetConfirm();
    REQUIRE (pane.resetConfirmIsOpen());
    CHECK (gc::String (gc::ui::LibraryPane::resetTitleText()) == "RESET PROJECT?");
    pane.mouseDown (makeMouseEvent (pane, pane.overlayConfirmCell().toFloat().getCentre(), 1));
    CHECK_FALSE (pane.resetConfirmIsOpen());
    CHECK (listener.resetConfirms == 1);
    CHECK (listener.resetCancels == 0);
}

TEST_CASE ("story 22: the reset copy is ASCII-only and names what it clears and what it keeps")
{
    const gc::String title (gc::ui::LibraryPane::resetTitleText());
    const gc::String body (gc::ui::LibraryPane::resetBodyText());
    CHECK (title == "RESET PROJECT?");
    for (const auto* text : { gc::ui::LibraryPane::resetTitleText(), gc::ui::LibraryPane::resetBodyText() })
        for (const char* c = text; *c != 0; ++c)
            CHECK ((unsigned char) *c >= 32);
    CHECK (body.contains ("pads"));
    CHECK (body.contains ("patterns"));
    CHECK (body.contains ("tracks"));
    CHECK (body.contains ("clips"));
    CHECK (body.contains ("regions"));
    CHECK (body.contains ("mixer"));
    CHECK (body.contains ("Undo history is cleared"));
    CHECK (body.contains ("cannot be undone"));
    CHECK (body.contains ("sample library is kept"));
}

//==============================================================================
// Story 37 phase 0 (spike): the computed finding F4 - the five fixed-width
// editor button cells (88 + 88 + 72 + 88 + 88 = 424 px) in a row 16 px
// narrower than the pane. Pinned before anything is designed around it.
//==============================================================================

TEST_CASE ("story 37 spike: the sample editor's button cells fit the pane at 355 / 401 / 748 px")
{
    EditorListener listener;
    gc::ui::SampleEditor editor (listener);
    for (const int width : { 355, 401, 748 })
    {
        editor.setSize (width, 700);
        editor.setEntry (makeEntryFeed ("Take 1"));
        INFO ("width = " << width);
        const std::pair<const char*, juce::Rectangle<int>> cells[] = {
            { "TRIM", editor.trimCell() },
            { "NORMALISE", editor.normCell() },
            { "BACK", editor.backCell() },
            { "TRIG", editor.auditionCell() },
            { "ASSIGN", editor.assignToggleCell() },
        };
        for (const auto& [name, cell] : cells)
        {
            INFO (name << " = [" << cell.getX() << "," << cell.getY() << " " << cell.getWidth() << "x"
                       << cell.getHeight() << "]");
            CHECK (cell.getWidth() >= 44);
            CHECK (cell.getHeight() >= 44);
            CHECK (cell.getX() >= 0);
            CHECK (cell.getRight() <= width);
        }
    }
}

//==============================================================================
// Story 37 (D37-b): zoom, pan and the visible-window mapping.
//==============================================================================

TEST_CASE ("story 37: frameAtX and xAtFrame round-trip at fit and at 4x zoom")
{
    EditorListener listener;
    gc::ui::SampleEditor editor (listener);
    editor.setSize (800, 700);
    editor.setEntry (makeEntryFeed ("Take 1"));
    const auto wave = editor.waveBounds();
    REQUIRE (wave.getWidth() > 0);

    const auto checkMapping = [&] (double maxFrameTolerance)
    {
        for (int i = 0; i <= 8; ++i)
        {
            const int x = wave.getX() + wave.getWidth() * i / 8;
            const std::int64_t frame = editor.frameAtX (x);
            const int x2 = editor.xAtFrame (frame);
            CHECK (std::abs (x2 - x) <= 1);
        }
        const auto zoom = editor.zoom();
        const double visible = zoom.framesPerPx * (double) wave.getWidth();
        for (int i = 0; i <= 8; ++i)
        {
            const std::int64_t frame = (std::int64_t) (zoom.firstFrame + visible * (double) i / 8.0);
            const int x = editor.xAtFrame (frame);
            const std::int64_t frame2 = editor.frameAtX (x);
            CHECK (std::abs ((double) (frame2 - frame)) <= maxFrameTolerance);
        }
    };

    // Fit: firstFrame 0, the whole entry across the wave width.
    const auto fit = editor.zoom();
    CHECK (fit.firstFrame == 0.0);
    CHECK (fit.framesPerPx == doctest::Approx (9600.0 / (double) wave.getWidth()));
    CHECK (editor.frameAtX (wave.getX()) == 0);
    CHECK (editor.frameAtX (wave.getRight()) == 9600);
    checkMapping (std::ceil (fit.framesPerPx) + 1.0);

    // Pinch in 4x at the centre: framesPerPx is a quarter of fit.
    const int centreX = wave.getX() + wave.getWidth() / 2;
    editor.mouseMagnify (makeMouseEvent (editor, juce::Point<float> ((float) centreX, (float) wave.getCentreY()), 1000), 4.0f);
    const auto fourX = editor.zoom();
    CHECK (fourX.framesPerPx == doctest::Approx (fit.framesPerPx / 4.0).epsilon (1e-6));
    CHECK (fourX.firstFrame > 0.0);
    checkMapping (std::ceil (fourX.framesPerPx) + 1.0);
}

TEST_CASE ("story 37: a pinch keeps the frame under the fingers")
{
    EditorListener listener;
    gc::ui::SampleEditor editor (listener);
    editor.setSize (800, 700);
    editor.setEntry (makeEntryFeed ("Take 1"));
    const auto wave = editor.waveBounds();

    for (const float scale : { 2.5f, 1.5f })
    {
        const int focalX = wave.getX() + wave.getWidth() / 3 + 17;
        const std::int64_t before = editor.frameAtX (focalX);
        editor.mouseMagnify (makeMouseEvent (editor, juce::Point<float> ((float) focalX, (float) wave.getCentreY()), 1000), scale);
        const std::int64_t after = editor.frameAtX (focalX);
        CHECK (std::abs (after - before) <= 1);
    }
    CHECK (editor.zoom().framesPerPx < 9600.0 / (double) wave.getWidth());

    // The tightest pinch stops at one frame = 8 px wide.
    editor.mouseMagnify (makeMouseEvent (editor, juce::Point<float> ((float) wave.getCentreX(), (float) wave.getCentreY()), 1100), 100000.0f);
    const auto zoom = editor.zoom();
    CHECK (zoom.framesPerPx >= 1.0 / gc::ui::SampleEditor::kEditorMaxZoomPxPerFrame - 1e-9);
    CHECK (zoom.framesPerPx <= 1.0 / gc::ui::SampleEditor::kEditorMaxZoomPxPerFrame + 1e-3);
}

TEST_CASE ("story 37: a pinch-out returns to fit and never zooms out past it")
{
    EditorListener listener;
    gc::ui::SampleEditor editor (listener);
    editor.setSize (800, 700);
    editor.setEntry (makeEntryFeed ("Take 1"));
    const auto wave = editor.waveBounds();
    const double fitFramesPerPx = 9600.0 / (double) wave.getWidth();
    const auto centre = juce::Point<float> ((float) wave.getCentreX(), (float) wave.getCentreY());

    editor.mouseMagnify (makeMouseEvent (editor, centre, 1000), 4.0f);
    REQUIRE (editor.zoom().framesPerPx < fitFramesPerPx);

    // Pinch out past fit: returns exactly to fit (firstFrame 0; span 0).
    editor.mouseMagnify (makeMouseEvent (editor, centre, 1100), 0.1f);
    CHECK (editor.zoom().firstFrame == 0.0);
    CHECK (editor.zoom().framesPerPx == doctest::Approx (fitFramesPerPx));

    // Pinching out at fit stays at fit.
    editor.mouseMagnify (makeMouseEvent (editor, centre, 1200), 0.5f);
    CHECK (editor.zoom().firstFrame == 0.0);
    CHECK (editor.zoom().framesPerPx == doctest::Approx (fitFramesPerPx));
}

TEST_CASE ("story 37 follow-up: a pinch cancels an armed handle preview and zooms")
{
    EditorListener listener;
    gc::ui::SampleEditor editor (listener);
    editor.setSize (800, 700);
    editor.setEntry (makeEntryFeed ("Take 1"));
    const auto wave = editor.waveBounds();
    const double fitFramesPerPx = 9600.0 / (double) wave.getWidth();

    // Press near the IN handle: the handle preview is armed.
    editor.mouseDown (makeMouseEvent (editor, juce::Point<float> ((float) (wave.getX() + 4), (float) wave.getCentreY()), 1000));

    // 2026-12-25 (F166 hands-check): a pinch still zooms and cancels the armed
    // preview (a handle drag previews only - TRIM is the one commit).
    editor.mouseMagnify (makeMouseEvent (editor, juce::Point<float> ((float) wave.getCentreX(), (float) wave.getCentreY()), 1100), 4.0f);
    CHECK (editor.zoom().framesPerPx == doctest::Approx (fitFramesPerPx / 4.0).epsilon (1e-6));
    // Story 37 QA: the preview is RESTORED to the pre-pinch range (the handle
    // area tap never shifts the trim range), and the cancelled preview no
    // longer follows a drag.
    CHECK (editor.getInFrame() == 0);
    CHECK (editor.getOutFrame() == 9600);
    const std::int64_t inAfterPinch = editor.getInFrame();
    editor.mouseDrag (makeMouseEvent (editor, juce::Point<float> ((float) (wave.getX() + wave.getWidth() / 2), (float) wave.getCentreY()), 1120));
    CHECK (editor.getInFrame() == inAfterPinch);

    // The metadata readout format (QA: the hoisted metaText helper).
    CHECK (gc::ui::SampleEditor::metaText (1, 48000, 9600) == "1ch 48000Hz 0.20s");
    CHECK (gc::ui::SampleEditor::metaText (2, 44100, 0) == "2ch 44100Hz 0.00s");
}

TEST_CASE ("story 37: a drag on the waveform pans and commits nothing")
{
    EditorListener listener;
    gc::ui::SampleEditor editor (listener);
    editor.setSize (800, 700);
    editor.setEntry (makeEntryFeed ("Take 1"));
    const auto wave = editor.waveBounds();
    const auto centre = juce::Point<float> ((float) wave.getCentreX(), (float) wave.getCentreY());

    // Zoom 4x, then drag the body right: the visible window moves earlier.
    editor.mouseMagnify (makeMouseEvent (editor, centre, 1000), 4.0f);
    const double firstBefore = editor.zoom().firstFrame;
    REQUIRE (firstBefore > 0.0);

    const int startX = wave.getCentreX();
    editor.mouseDown (makeMouseEvent (editor, juce::Point<float> ((float) startX, (float) wave.getCentreY()), 2000));
    editor.mouseDrag (makeMouseEvent (editor, juce::Point<float> ((float) (startX + 2), (float) wave.getCentreY()), 2020));
    CHECK (editor.zoom().firstFrame == doctest::Approx (firstBefore));   // inside the 3 px slop: no pan
    editor.mouseDrag (makeMouseEvent (editor, juce::Point<float> ((float) (startX + 60), (float) wave.getCentreY()), 2040));
    editor.mouseUp (makeMouseEvent (editor, juce::Point<float> ((float) (startX + 60), (float) wave.getCentreY()), 2060));

    CHECK (editor.zoom().firstFrame < firstBefore);
    CHECK (editor.getInFrame() == 0);      // the handles never moved
    CHECK (editor.getOutFrame() == 9600);
    CHECK (listener.trims.empty());        // no commit
    CHECK (listener.normalises == 0);

    // At fit there is nothing to pan: a drag still commits nothing.
    gc::ui::SampleEditor fitted (listener);
    fitted.setSize (800, 700);
    fitted.setEntry (makeEntryFeed ("Take 1"));
    const auto fitWave = fitted.waveBounds();
    fitted.mouseDown (makeMouseEvent (fitted, juce::Point<float> ((float) fitWave.getCentreX(), (float) fitWave.getCentreY()), 3000));
    fitted.mouseDrag (makeMouseEvent (fitted, juce::Point<float> ((float) (fitWave.getCentreX() + 60), (float) fitWave.getCentreY()), 3020));
    fitted.mouseUp (makeMouseEvent (fitted, juce::Point<float> ((float) (fitWave.getCentreX() + 60), (float) fitWave.getCentreY()), 3040));
    CHECK (fitted.zoom().firstFrame == 0.0);
    CHECK (fitted.getInFrame() == 0);
    CHECK (fitted.getOutFrame() == 9600);
    CHECK (listener.trims.empty());
}

//==============================================================================
// Story 37 (D37-d): readouts and the trim steppers.
//==============================================================================

TEST_CASE ("story 37: the readout formats frames and seconds")
{
    CHECK (gc::ui::SampleEditor::formatFrames (0, 48000) == "00:00.000");
    CHECK (gc::ui::SampleEditor::formatFrames (4800, 48000) == "00:00.100");
    CHECK (gc::ui::SampleEditor::formatFrames (48000, 48000) == "00:01.000");
    CHECK (gc::ui::SampleEditor::formatFrames (44100 * 61, 44100) == "01:01.000");
    CHECK (gc::ui::SampleEditor::formatFrames (1234, 48000) == "00:00.026");
    CHECK (gc::ui::SampleEditor::formatFrames (-5, 48000) == "00:00.000");
    CHECK (gc::ui::SampleEditor::formatFrames (4800, 0) == "00:00.000");

    EditorListener listener;
    gc::ui::SampleEditor editor (listener);
    editor.setSize (800, 700);
    editor.setEntry (makeEntryFeed ("Take 1"));
    CHECK (editor.infoLineText() == "IN 00:00.000 (0)  OUT 00:00.200 (9600)  LEN 00:00.200");
    editor.setHandles (4800, 9600);
    CHECK (editor.infoLineText() == "IN 00:00.100 (4800)  OUT 00:00.200 (9600)  LEN 00:00.100");
}

TEST_CASE ("story 37: the steppers move a handle by 10 ms and never past the other handle or the ends")
{
    EditorListener listener;
    gc::ui::SampleEditor editor (listener);
    editor.setSize (800, 700);
    editor.setEntry (makeEntryFeed ("Take 1"));   // 9600 frames at 48000: 10 ms = 480 frames

    const auto tap = [&] (const juce::Rectangle<int>& cell, std::int64_t timeMs)
    {
        editor.mouseDown (makeMouseEvent (editor, cell.getCentre().toFloat(), timeMs));
        editor.mouseUp (makeMouseEvent (editor, cell.getCentre().toFloat(), timeMs + 10));
    };

    tap (editor.inPlusCell(), 1000);
    CHECK (editor.getInFrame() == 480);
    tap (editor.inMinusCell(), 1100);
    CHECK (editor.getInFrame() == 0);
    tap (editor.inMinusCell(), 1200);      // at the start: inert
    CHECK (editor.getInFrame() == 0);

    tap (editor.outMinusCell(), 1300);
    CHECK (editor.getOutFrame() == 9120);
    tap (editor.outPlusCell(), 1400);
    CHECK (editor.getOutFrame() == 9600);
    tap (editor.outPlusCell(), 1500);      // at the end: inert
    CHECK (editor.getOutFrame() == 9600);

    // Never past the other handle.
    editor.setHandles (4320, 4800);
    tap (editor.inPlusCell(), 1600);
    CHECK (editor.getInFrame() == 4800);
    CHECK (editor.getOutFrame() == 4800);
    editor.setHandles (4320, 4800);
    tap (editor.outMinusCell(), 1700);
    CHECK (editor.getOutFrame() == 4320);

    // The steppers only move the UI-transient handles: no commit happened;
    // TRIM still commits exactly once.
    CHECK (listener.trims.empty());
    editor.setHandles (0, 9600);
    tap (editor.inPlusCell(), 1800);
    editor.mouseDown (makeMouseEvent (editor, editor.trimCell().getCentre().toFloat(), 1900));
    REQUIRE (listener.trims.size() == 1);
    CHECK (listener.trims[0].first == 480);
    CHECK (listener.trims[0].second == 9600);

    // A 44.1 kHz entry steps 441 frames (10 ms rounded to whole frames).
    gc::ui::SampleEditor other (listener);
    other.setSize (800, 700);
    auto feed = makeEntryFeed ("Take 2");
    feed.sampleRate = 44100;
    feed.lengthSamples = 4410;
    other.setEntry (feed);
    other.mouseDown (makeMouseEvent (other, other.outMinusCell().getCentre().toFloat(), 2000));
    other.mouseUp (makeMouseEvent (other, other.outMinusCell().getCentre().toFloat(), 2020));
    CHECK (other.getOutFrame() == 4410 - 441);

    // QA: a stepper commits on RELEASE inside its cell - a pinch or drag
    // starting on the cell changes nothing.
    other.mouseDown (makeMouseEvent (other, other.inPlusCell().getCentre().toFloat(), 2100));
    other.mouseDrag (makeMouseEvent (other, other.waveBounds().getCentre().toFloat(), 2120));
    other.mouseUp (makeMouseEvent (other, other.waveBounds().getCentre().toFloat(), 2140));
    CHECK (other.getInFrame() == 0);
}

TEST_CASE ("story 37: every editor cell is at least 44 px at 355 and 748 px")
{
    EditorListener listener;
    gc::ui::SampleEditor editor (listener);
    for (const int width : { 355, 748 })
    {
        editor.setSize (width, 700);
        editor.setEntry (makeEntryFeed ("Take 1"));
        INFO ("width = " << width);

        const std::pair<const char*, juce::Rectangle<int>> cells[] = {
            { "IN -", editor.inMinusCell() },
            { "IN +", editor.inPlusCell() },
            { "OUT -", editor.outMinusCell() },
            { "OUT +", editor.outPlusCell() },
            { "TRIM", editor.trimCell() },
            { "NORMALISE", editor.normCell() },
            { "BACK", editor.backCell() },
            { "TRIG", editor.auditionCell() },
            { "ASSIGN", editor.assignToggleCell() },
        };
        for (const auto& [name, cell] : cells)
        {
            INFO (name << " = [" << cell.getX() << "," << cell.getY() << " " << cell.getWidth() << "x"
                       << cell.getHeight() << "]");
            CHECK (cell.getWidth() >= 44);
            CHECK (cell.getHeight() >= 44);
            CHECK (cell.getX() >= 0);
            CHECK (cell.getRight() <= width);
        }
        // The four steppers are 64 px wide, 44 px tall, and no two cells overlap.
        for (const auto& cell : { editor.inMinusCell(), editor.inPlusCell(), editor.outMinusCell(), editor.outPlusCell() })
        {
            CHECK (cell.getWidth() == 64);
            CHECK (cell.getHeight() == 44);
        }
        for (std::size_t i = 0; i < std::size (cells); ++i)
            for (std::size_t j = i + 1; j < std::size (cells); ++j)
                CHECK_FALSE (cells[i].second.intersects (cells[j].second));

        if (width < 560)
        {
            // D37-e: the narrow row wraps to two rows.
            CHECK (editor.backCell().getY() == editor.trimCell().getY());
            CHECK (editor.auditionCell().getY() > editor.trimCell().getY());
            CHECK (editor.assignToggleCell().getY() == editor.auditionCell().getY());
        }
        else
        {
            CHECK (editor.assignToggleCell().getY() == editor.trimCell().getY());
        }
    }
}

//==============================================================================
// Epic 2 review-gate UI regressions (2026-12-25).
//==============================================================================

TEST_CASE ("story 37 QA: a tap in an open chooser gap is inert (nothing behind it moves)")
{
    EditorListener listener;
    gc::ui::SampleEditor editor (listener);
    editor.setSize (355, 624);
    editor.setEntry (makeEntryFeed ("Take 1"));
    editor.mouseDown (makeMouseEvent (editor, editor.assignToggleCell().getCentre().toFloat(), 1000));
    REQUIRE (editor.chooserOpen());
    const std::int64_t inBefore = editor.getInFrame();
    const std::int64_t outBefore = editor.getOutFrame();

    // A gap between two pad cells (and just outside the chooser's cells but
    // inside its pane) must not fall through to the steppers/wave behind it.
    const auto a = editor.chooserPadCell (0, 0);
    const auto b = editor.chooserPadCell (0, 1);
    REQUIRE_FALSE (a.intersects (b));
    const juce::Point<int> gap ((a.getRight() + b.getX()) / 2, a.getCentreY());
    editor.mouseDown (makeMouseEvent (editor, gap.toFloat(), 1010));
    editor.mouseUp (makeMouseEvent (editor, gap.toFloat(), 1020));
    CHECK (listener.assigns.empty());
    CHECK (editor.getInFrame() == inBefore);
    CHECK (editor.getOutFrame() == outBefore);
    CHECK (editor.chooserOpen());
}

TEST_CASE ("story 37 QA: a resize re-clamps the zoom window to the new minimum span")
{
    EditorListener listener;
    gc::ui::SampleEditor editor (listener);
    editor.setSize (400, 700);
    editor.setEntry (makeEntryFeed ("Take 1"));
    const auto wave = editor.waveBounds();
    editor.mouseMagnify (makeMouseEvent (editor, juce::Point<float> ((float) wave.getCentreX(),
                                                                    (float) wave.getCentreY()), 1000), 100000.0f);
    const auto tight = editor.zoom();
    CHECK (tight.framesPerPx >= 1.0 / gc::ui::SampleEditor::kEditorMaxZoomPxPerFrame - 1e-9);
    const double firstBefore = tight.firstFrame;
    editor.setSize (800, 700);
    editor.resized();
    CHECK (editor.zoom().framesPerPx >= 1.0 / gc::ui::SampleEditor::kEditorMaxZoomPxPerFrame - 1e-9);
    CHECK (editor.zoom().firstFrame >= 0.0);
    CHECK (editor.zoom().firstFrame <= gc::maxOf (0.0, firstBefore + 1e-6));
}

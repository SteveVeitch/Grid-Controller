#pragma once

#include "ui/fw/All.h"

#include "Constants.h"
#include "engine/Telemetry.h"
#include "ui/ArrangeTimeline.h"
#include "ui/LibraryPane.h"
#include "ui/ConfirmCard.h"
#include "ui/ManualPane.h"
#include "ui/Mixer.h"
#include "ui/PadGrid.h"
#include "ui/ProgramEditor.h"
#include "ui/ProjectPane.h"
#include "ui/Sequencer.h"
#include "ui/SessionGrid.h"
#include "base/String.h"
#include "base/StringArray.h"
#include "base/Math.h"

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
// Every tab hosts its shared child now: the Steps pane hosts the Sequencer
// component (story 9), the Library pane the LibraryPane + SampleEditor
// (story 11), the Mix pane the Mixer (story 13) and the Session/Arrange panes
// the SessionGrid + ArrangeTimeline (story 14) — no fake controls, no
// placeholder labels left (the Export card arrives with story 16 inside the
// Arrange pane).
//
// Selection (tab, selected pad) is UI-transient: never persisted, never engine
// state (AD-24). The fold transition is responsive resized() only — nothing
// restarts, and the cover-screen transport placement is story 17's refinement.
//
// Both shells host this view (AD-1: the shared component tree owns all pane
// choreography; no shell fork). The view owns its PadGrid, ProgramEditor and
// Sequencer children; the shells wire their listeners through the constructor.
//==============================================================================
class MainView final : public gc::Component
                      , private LibraryPane::Listener
                      , private ManualPane::Listener
                      , private ProjectPane::Listener
                      , private ConfirmCard::Listener
                      , private gc::Timer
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
        // 2026-12-10: the "return to the start" gesture. Stop preserves the
        // position (AD-4), so a Stop tap on an already-stopped transport is
        // the rewind; the Arrange bar ruler also asks for a bar directly.
        virtual void mainViewLocateRequested (int bar) = 0;
        virtual void mainViewMetronomeSet (bool enabled) = 0;
        // Story 10: the record arm and undo buttons (the record's target
        // derives from the commanded overlay — loopback-1; the undo op runs
        // on the engine thread), plus the Q drawer's and the Sequencer card's
        // shared commands (count-in bars, quantise strength, note repeat,
        // quantise-now — every gesture is ONE undoable command or an explicit
        // engine target state).
        virtual void mainViewRecordSet (bool armed) = 0;
        virtual void mainViewUndoPressed() = 0;
        // Story 29 (Epic 2 W1): a 350 ms hold on Undo is the one redo gesture.
        virtual void mainViewRedoPressed() = 0;
        virtual void mainViewCountInSet (int bars) = 0;
        virtual void mainViewQuantiseStrengthSet (int strength) = 0;
        virtual void mainViewNoteRepeatSet (bool enabled) = 0;
        virtual void mainViewQuantiseNow() = 0;
        // The tempo drawer's nudge (2026-12-05): ONE undoable SetTempoCommand
        // per tap, derived from the shell's doc mirror + the core's ONE nudge
        // rule (`nudgedTempoMilliBpm` — at a bound the move is inert).
        virtual void mainViewTempoNudged (int deltaMilliBpm) = 0;
        // Story 11 (CAP-3): the Library pane's capture/editor/audition
        // callbacks (the LibraryPane::Listener surface, routed through this
        // one). The capture card's record/stop is an explicit target state
        // (the loopback-1 overlay); the editor's trim/normalise are the mint
        // gestures (one mint each, AD-19); the assign gesture is the ONE
        // undoable program command (the padGridAssignChosen template); the
        // audition is the hash-level trigger / the stopHashVoices stop.
        virtual void libraryRecordSet (bool recording) = 0;
        virtual void libraryRowOpened (const gc::String& hashHex) = 0;
        virtual void libraryTrimRequested (const gc::String& hashHex, std::int64_t inFrame, std::int64_t outFrame) = 0;
        virtual void libraryNormaliseRequested (const gc::String& hashHex) = 0;
        virtual void libraryAssignChosen (const gc::String& hashHex, int bank, int pad) = 0;
        virtual void libraryAuditionSet (const gc::String& hashHex, bool play) = 0;
        // Story 15 (D9/CAP-3's ledgered leg): the chooser's TRACK target —
        // ONE AddRegionCommand in the shell (a region at the playhead's bar,
        // whole-source trim, loop off; the cache mints first).
        virtual void libraryAssignToTrackChosen (const gc::String& hashHex, std::int64_t trackId) = 0;
        //======================================================================
        // Story 16a (D1/D7/D9): the import control, the tag editor and the
        // removal gesture - routed verbatim from the LibraryPane::Listener
        // surface; the shells implement them once.
        //======================================================================
        virtual void libraryImportRequested() = 0;
        virtual void libraryImportConfirmed() {}
        virtual void libraryImportCancelled() {}
        virtual void libraryTagsSet (const gc::String& hashHex, const gc::StringArray& tags) = 0;
        virtual void libraryRemoveRequested (const gc::String& hashHex) = 0;
        virtual void libraryRemoveConfirmed (const gc::String& hashHex) = 0;
        virtual void libraryRemoveCancelled() {}
        // Story 22 (owner request 2026-12-15): the Library pane's RESET PROJECT
        // control — the shell issues the engine's reset command (defaults keep
        // listener implementations without the control compiling).
        virtual void libraryResetConfirmed() {}
        virtual void libraryResetCancelled() {}
        // Story 35 (D35-a/D35-b): the project browser overlay's operations.
        // The shell issues create/open/rename/duplicate/delete/reset; defaults
        // keep listener implementations without the project screen compiling.
        virtual void libraryProjectsRequested() {}
        virtual void projectCreateRequested() {}
        virtual void projectOpenRequested (const gc::String&) {}
        virtual void projectRenameRequested (const gc::String&) {}
        virtual void projectDuplicateRequested() {}
        virtual void projectDeleteRequested (const gc::String&) {}
        virtual void projectResetRequested() {}
        // Story 48 (D48-c): the shared confirmation card's outcome. The key
        // names which confirmation; the shell decides what it issues.
        virtual void mainViewConfirmChosen (const gc::String&, bool) {}
    };

    // The transport strip's feed — everything comes from telemetry (AD-4),
    // materialised by the shell (strings off-RT only).
    struct TransportState
    {
        std::int64_t playheadSamples = 0;
        int rateHz = (int) gc::core::kDefaultSampleRateHz;
        int tempoMilliBpm = gc::core::kDefaultTempoMilliBpm;
        bool playing = false;
        bool metronome = false;
        int activeVoices = 0;
        int maxVoices = gc::core::kMaxVoices;
        double lastTouchDeltaMs = 0.0;   // the measured capture-to-RT delta (AD-4)
        bool hasTouchDelta = false;
        gc::String refusalText;        // the materialised refusal reason (empty = none)
    // Story 28.3 (Epic 1 retro A14): a pane's refusal reason (the Steps pane's
    // refused note move), shell-latched for three seconds - shown in the
    // message slot in the danger token when no notice is active.
    gc::String paneRefusalText;
        // Story 20 follow-up: a short-lived friendly notice (e.g. an assign
        // that is already the pad's state). Rendered in the accent token in
        // place of the refusal while it is active; the shell expires it.
        gc::String noticeText;
        // Story 10 (AD-22/AD-24): the record/Q/undo surface's feeds — record
        // arm + note repeat are the engine's reflected target states (the
        // taps derive from the shell's commanded overlays), the capture
        // phase/count-in beat are RT telemetry, and count-in/strength are
        // the doc mirror's values (the drawer's cells render them).
        bool recordArmed = false;
        bool noteRepeat = false;
        int countInBars = gc::core::kDefaultCountInBars;
        int quantiseStrength = gc::core::kDefaultQuantiseStrength;
        int capturePhase = 0;            // the engine's CapturePhase values (0 idle / 1 countIn / 2 capturing)
        int countInBeat = 0;             // the count-in beat in progress (1-based; 0 = none)
        // Story 18 (AD-12/AD-21): the playback-only output mode (Bluetooth) —
        // the engine's reflected flag. The transport strip shows the persistent
        // timing warning (replacing the latency chip) and dims the record
        // affordance; the pad grid paints its performance-disabled outline.
        bool playbackOnly = false;
        // Story 28.2 (Epic 1 retro A14): the chrome honesty cells - the
        // classified output route (io::OutputRoute value) and its device name,
        // the granted device buffer in frames and the controller's save state
        // (project::SaveState value). Shell-fed; the view only formats them.
        int outputRoute = 0;              // 0 unknown / 1 wired / 2 bluetooth
        gc::String outputRouteName;
        int bufferFrames = 0;             // 0 = no stream yet
        int saveState = 0;                // 0 closed / 1 readOnly / 2 saved / 3 autosaved / 4 unsaved
        // Story 29 (Epic 2 W1): the undo/redo availability from the engine
        // telemetry frame (the Undo cell's dimmed label and hint).
        int undoDepth = 0;
        int redoDepth = 0;
    };

    MainView (PadGrid::Listener& padListener, ProgramEditor::Listener& editorListener,
              Sequencer::Listener& sequencerListener, Listener& mainListener,
              Mixer::Listener& mixerListener, SessionGrid::Listener& sessionListener,
              ArrangeTimeline::Listener& arrangeListener, bool compact = false)
        : listener (mainListener),
          padGrid (padListener),
          programEditor (editorListener),
          sequencer (sequencerListener),
          mixer (mixerListener, compact),
          libraryPane (*this),
          sessionGrid (sessionListener),
          arrangeTimeline (arrangeListener),
          projectPane (*this),
          manualPane (*this),
          confirmCard (*this)
    {
        setOpaque (true);
        compactDensity = compact;
        addAndMakeVisible (padGrid);
        // Story 32.1 (Epic 2 W3, D32-a): the Program editor is hosted in the
        // same vertical-only viewport as the Mixer (the melodic card's lower
        // controls exceed the cover's pane height; no horizontal scrolling).
        addChildComponent (programViewport);
        programViewport.setViewedComponent (&programEditor, false);
        programViewport.setScrollBarsShown (true, false, true, false);
        programViewport.setScrollBarThickness (44);
        programViewport.setSingleStepSizes (44, 44);
        programViewport.setScrollOnDragMode (gc::Viewport::ScrollOnDragMode::never);
        programEditor.onContentHeightChanged = [this] { fitProgramToViewport(); };
        programViewport.onVisibleAreaChanged = [this]
        {
            programEditor.setVisibleArea (programViewport.getViewArea());
        };
        programViewport.setVisible (false);
        addAndMakeVisible (sequencer);
        sequencer.setVisible (false);
        addAndMakeVisible (libraryPane);
        libraryPane.setVisible (false);
        // Story 17 (DG1): the Mixer is hosted in a vertical-only viewport —
        // 8 compact rows (132 dp each) + master + the insert card exceed the
        // cover's pane height, and horizontal scrolling is never allowed. The
        // density is width-derived below.
        addChildComponent (mixerViewport);
        mixerViewport.setViewedComponent (&mixer, false);
        mixerViewport.setScrollBarsShown (true, false, true, false);
        mixerViewport.setScrollBarThickness (44);
        mixerViewport.setSingleStepSizes (44, 44);
        mixerViewport.setScrollOnDragMode (gc::Viewport::ScrollOnDragMode::never);
        mixer.onContentHeightChanged = [this] { fitMixerToViewport(); };
        mixerViewport.setVisible (false);
        // Story 14: the Session/Arrange panes are the shared SessionGrid and
        // ArrangeTimeline children (the placeholder labels retired).
        addAndMakeVisible (sessionGrid);
        sessionGrid.setVisible (false);
        addAndMakeVisible (arrangeTimeline);
        arrangeTimeline.setVisible (false);
        // Story 23: the user manual overlay is the last-added child (topmost);
        // hidden until the Library pane's ? cell opens it.
        // Story 35: the project browser overlay sits directly beneath the
        // manual (last-but-one; hidden until the Library PROJECTS cell opens).
        addChildComponent (projectPane);
        addChildComponent (manualPane);
        // Story 48: the confirmation card is the topmost overlay (a modal
        // prompt over everything, hidden until a shell asks for one).
        addChildComponent (confirmCard);
    }

    //==========================================================================
    // One-home feeds (message thread; guarded repaints — the 10 Hz tick pushes
    // the same state most ticks, so an unchanged feed repaints nothing).
    //==========================================================================
    void setTransportState (const TransportState& state)
    {
        if (state.playheadSamples == transport.playheadSamples && state.rateHz == transport.rateHz
            && state.tempoMilliBpm == transport.tempoMilliBpm && state.playing == transport.playing
            && state.metronome == transport.metronome && state.activeVoices == transport.activeVoices
            && state.maxVoices == transport.maxVoices && state.lastTouchDeltaMs == transport.lastTouchDeltaMs
            && state.hasTouchDelta == transport.hasTouchDelta && state.refusalText == transport.refusalText
            && state.noticeText == transport.noticeText && state.paneRefusalText == transport.paneRefusalText
            && state.recordArmed == transport.recordArmed && state.noteRepeat == transport.noteRepeat
            && state.countInBars == transport.countInBars && state.quantiseStrength == transport.quantiseStrength
            && state.capturePhase == transport.capturePhase && state.countInBeat == transport.countInBeat
            && state.playbackOnly == transport.playbackOnly
            && state.outputRoute == transport.outputRoute && state.outputRouteName == transport.outputRouteName
            && state.bufferFrames == transport.bufferFrames && state.saveState == transport.saveState
            && state.undoDepth == transport.undoDepth && state.redoDepth == transport.redoDepth)
            return;
        const bool warningChanged = state.playbackOnly != transport.playbackOnly;
        transport = state;
        if (warningChanged)
            layoutPanes();   // story 18: the warning band changes the pane height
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

    // Story 17 (DG1): the density is derived from the pane width (the Fold7
    // cover ~355–411 logical px is compact; the unfolded 748 and the Windows
    // 1180 stay expanded above the threshold). A fold transition is a resize,
    // so the same content reflows — nothing restarts (AD-2).
    void setCompactMode (bool shouldBeCompact)
    {
        if (compactDensity == shouldBeCompact)
            return;
        compactDensity = shouldBeCompact;
        mixer.setCompact (shouldBeCompact);
        layoutPanes();
        repaint();
    }
    [[nodiscard]] bool isCompactDensity() const noexcept { return compactDensity; }
    [[nodiscard]] bool mixerScrollsHorizontally() const noexcept { return mixerViewport.canScrollHorizontally(); }
    [[nodiscard]] int mixerViewportWidth() const noexcept { return mixerViewport.getWidth(); }
    // Story 32.1: the Program viewport's scroll reach readout (0 when the card fits).
    [[nodiscard]] int programScrollMax() const noexcept
    {
        return gc::maxOf (0, programEditor.contentHeight() - programViewport.getMaximumVisibleHeight());
    }
    [[nodiscard]] bool programViewportVisible() const noexcept { return programViewport.isVisible(); }

    //==========================================================================
    // Story 18 (AD-12/AD-21) — the playback-only warning surface's test seams
    // (the paint path reads exactly these).
    //==========================================================================
    [[nodiscard]] bool warningVisible() const noexcept { return transport.playbackOnly; }
    // Story 28.2: the fed transport state read back for the headless tests
    // (proves a new chrome field is stored, not skipped by the equality guard).
    [[nodiscard]] const TransportState& transportStateForTests() const noexcept { return transport; }
    [[nodiscard]] bool latencyChipVisible() const noexcept { return ! transport.playbackOnly; }
    [[nodiscard]] bool recordButtonDimmed() const noexcept { return transport.playbackOnly; }
    // Story 29 (Epic 2 W1): the Undo hold gesture's seams - the hold is armed
    // from mouseDown, fires redo once at kHoldGestureMs (triggerUndoHold is the
    // timer's body and the tests' seam), and release fires undo otherwise.
    [[nodiscard]] bool undoHoldPending() const noexcept { return undoPressArmed; }
    [[nodiscard]] bool undoHoldActive() const noexcept { return undoHoldFired; }
    [[nodiscard]] bool undoHintDimmed() const noexcept { return transport.redoDepth == 0; }
    [[nodiscard]] bool undoLabelDimmed() const noexcept { return transport.undoDepth == 0 && ! undoHoldFired; }
    [[nodiscard]] bool undoHoldTimerRunning() const noexcept { return isTimerRunning(); }
    void triggerUndoHold()
    {
        stopTimer();
        if (! undoPressArmed || undoHoldFired)
            return;
        undoHoldFired = true;
        listener.mainViewRedoPressed();
        repaint();
    }
    [[nodiscard]] static const char* warningText() noexcept
    {
        return "BLUETOOTH: PLAYBACK ONLY - TIMING UNRELIABLE";
    }
    [[nodiscard]] gc::Rect<int> warningBounds() const
    {
        if (! transport.playbackOnly)
            return {};
        return appBounds()
            .withTrimmedBottom (stripBlockHeight() + tabBarH + (openDrawer != Drawer::none ? drawerH : 0))
            .removeFromBottom (warningH);
    }

    //==========================================================================
    // The tempo control (2026-12-05): the transport strip's tempo cell is a
    // visible 44 dp button that toggles the tempo drawer (the Q drawer's
    // sibling — mutually exclusive). Public readouts for the headless tests.
    //==========================================================================
    // Story 28.2 (Epic 1 retro A14): the chrome honesty cells' ONE formatters -
    // the exact painted strings (pinned by the headless tests). Pure static so
    // both the paint and the tests read the same rule.
    //   route:  0 unknown -> "output unknown"; 1 wired -> the device name or
    //           "wired output"; 2 bluetooth -> "BT: <name>" or "BT route".
    //   buffer: one granted device buffer in ms ("buf 80.0ms"); "buf --" with
    //           no stream (it is ONE buffer, never a round-trip latency).
    //   save:   0 closed -> "--"; 1 -> "READ ONLY"; 2 -> "SAVED";
    //           3 -> "AUTOSAVED"; 4 -> "UNSAVED".
    [[nodiscard]] static gc::String formatOutputRoute (int route, const gc::String& name);
    [[nodiscard]] static gc::String formatBufferMs (int bufferFrames, double sampleRateHz);
    [[nodiscard]] static gc::String formatSaveState (int saveState);

    [[nodiscard]] gc::Rect<int> tempoCellBounds() const;
    [[nodiscard]] gc::Rect<int> tempoDrawerCell (int index) const;

    // Story 28.0 (Epic 1 retro A14): the transport strip's data-cell rects -
    // the headless measurement seam (the paint path reads exactly these). The
    // status line is the story-28.2 24 px band (empty before it lands).
    struct ChromeCells
    {
        gc::Rect<int> statusLine;
        gc::Rect<int> line1;
        gc::Rect<int> outputCell;
        gc::Rect<int> line2;
        gc::Rect<int> noticeSlot;
    };
    [[nodiscard]] ChromeCells chromeCells() const;
    [[nodiscard]] bool isTempoDrawerOpen() const noexcept { return openDrawer == Drawer::tempo; }
    [[nodiscard]] bool isQuantiseDrawerOpen() const noexcept { return openDrawer == Drawer::quantise; }
    [[nodiscard]] bool tempoCellWide() const noexcept { return getWidth() >= tempoWideMinWidth; }

    // The panes the shells wire into (owned here; the children outlive feeds).
    [[nodiscard]] PadGrid& performGrid() noexcept { return padGrid; }
    [[nodiscard]] ProgramEditor& editor() noexcept { return programEditor; }
    [[nodiscard]] Sequencer& stepsPane() noexcept { return sequencer; }   // story 9
    [[nodiscard]] LibraryPane& library() noexcept { return libraryPane; }   // story 11
    [[nodiscard]] Mixer& mixerPane() noexcept { return mixer; }   // story 13
    [[nodiscard]] SessionGrid& sessionPane() noexcept { return sessionGrid; }   // story 14
    [[nodiscard]] ArrangeTimeline& arrangePane() noexcept { return arrangeTimeline; }   // story 14

    // Android system-bar / taskbar bottom inset (logical px; Windows passes 0).
    // The Android shell reports the OS's reserved bottom area (One UI's
    // navigation bar / unfolded taskbar overlays an edge-to-edge window), and
    // the whole strip layout moves above it so every tab stays tappable.
    void setSafeAreaBottom (int inset)
    {
        inset = gc::maxOf (0, inset);
        if (inset == safeAreaBottom)
            return;
        safeAreaBottom = inset;
        layoutPanes();
        repaint();
    }
    [[nodiscard]] int safeAreaBottomForTests() const noexcept { return safeAreaBottom; }

    // Story 49: the top status-bar / cutout inset (logical px; Windows passes 0).
    // The Android shell draws edge-to-edge behind a transparent status bar, so
    // the pane area starts below the OS's reserved top area (the mirror of the
    // bottom inset above).
    void setSafeAreaTop (int inset)
    {
        inset = gc::maxOf (0, inset);
        if (inset == safeAreaTop)
            return;
        safeAreaTop = inset;
        layoutPanes();
        repaint();
    }
    [[nodiscard]] int safeAreaTopForTests() const noexcept { return safeAreaTop; }

    //==========================================================================
    // LibraryPane::Listener — the pane's callbacks routed verbatim to the
    // shell's listener (the shapes are the pane's own surface; the shell
    // implements them once, on MainView::Listener).
    //==========================================================================
    void libraryRecordSet (bool recording) override { listener.libraryRecordSet (recording); }
    void libraryRowOpened (const gc::String& hashHex) override { listener.libraryRowOpened (hashHex); }
    void libraryTrimRequested (const gc::String& hashHex, std::int64_t inFrame, std::int64_t outFrame) override
    {
        listener.libraryTrimRequested (hashHex, inFrame, outFrame);
    }
    void libraryNormaliseRequested (const gc::String& hashHex) override { listener.libraryNormaliseRequested (hashHex); }
    void libraryAssignChosen (const gc::String& hashHex, int bank, int pad) override
    {
        listener.libraryAssignChosen (hashHex, bank, pad);
    }
    void libraryAssignToTrackChosen (const gc::String& hashHex, std::int64_t trackId) override
    {
        // Story 15 (D9): the assign-to-track leg routes verbatim (the shell
        // mints the ONE AddRegionCommand and pre-mints the cache).
        listener.libraryAssignToTrackChosen (hashHex, trackId);
    }
    void libraryAuditionSet (const gc::String& hashHex, bool play) override
    {
        listener.libraryAuditionSet (hashHex, play);
    }

    //==========================================================================
    // Story 16a (D1/D7/D9): the import control, tag editor and removal
    // gesture callbacks — routed verbatim (the shell's ONE commands).
    //==========================================================================
    void libraryImportRequested() override { listener.libraryImportRequested(); }
    void libraryImportConfirmed() override { listener.libraryImportConfirmed(); }
    void libraryImportCancelled() override { listener.libraryImportCancelled(); }
    void libraryTagsSet (const gc::String& hashHex, const gc::StringArray& tags) override
    {
        listener.libraryTagsSet (hashHex, tags);
    }
    void libraryRemoveRequested (const gc::String& hashHex) override { listener.libraryRemoveRequested (hashHex); }
    void libraryRemoveConfirmed (const gc::String& hashHex) override { listener.libraryRemoveConfirmed (hashHex); }
    void libraryRemoveCancelled() override { listener.libraryRemoveCancelled(); }
    // Story 22: the RESET PROJECT confirmation routes verbatim.
    void libraryResetConfirmed() override { listener.libraryResetConfirmed(); }
    void libraryResetCancelled() override { listener.libraryResetCancelled(); }
    // Story 23: the Library ? cell opens the in-app manual overlay, which
    // MainView owns (no shell round trip; MainView::Listener is unchanged).
    void libraryManualRequested() override { openManual(); }
    // Story 23: the overlay's CLOSE cell.
    void manualCloseRequested() override { closeManual(); }
    // Story 35: the Library PROJECTS cell opens the shared project browser
    // overlay; the shell refreshes the list through the listener.
    void libraryProjectsRequested() override
    {
        openProjects();
        listener.libraryProjectsRequested();
    }
    // Story 35: the project browser's operations route to the shell after the
    // overlay closes, so the resulting card is visible in the Library pane.
    void projectOpenRequested (const gc::String& name) override
    {
        closeProjects();
        listener.projectOpenRequested (name);
    }
    void projectCreateRequested() override
    {
        closeProjects();
        listener.projectCreateRequested();
    }
    void projectRenameRequested (const gc::String& newName) override
    {
        closeProjects();
        listener.projectRenameRequested (newName);
    }
    void projectDuplicateRequested() override
    {
        closeProjects();
        listener.projectDuplicateRequested();
    }
    void projectDeleteRequested (const gc::String& name) override
    {
        closeProjects();
        listener.projectDeleteRequested (name);
    }
    void projectResetRequested() override
    {
        closeProjects();
        listener.projectResetRequested();
    }
    void projectCloseRequested() override { closeProjects(); }

    //==========================================================================
    // Story 23 - the user manual overlay's test seams.
    //==========================================================================
    [[nodiscard]] bool manualOpen() const noexcept { return manualPane.isVisible(); }
    [[nodiscard]] ManualPane& manual() noexcept { return manualPane; }
    // Story 35 - the project browser overlay's test seams.
    [[nodiscard]] bool projectsOpen() const noexcept { return projectPane.isVisible(); }
    [[nodiscard]] ProjectPane& projects() noexcept { return projectPane; }

    // Story 48 (D48-c): the shared confirmation card (the shell opens it
    // through ShellOrchestration and answers mainViewConfirmChosen).
    struct ConfirmRequest
    {
        gc::String key;
        gc::String title;
        gc::String message;
        gc::String confirmLabel;
        gc::String cancelLabel;
    };
    void openConfirm (const ConfirmRequest& request)
    {
        openDrawer = Drawer::none;
        drawerDrag = DrawerDrag::none;
        if (manualPane.isVisible())
            closeManual();
        if (projectPane.isVisible())
            closeProjects();
        openConfirmKey_ = request.key;
        layoutPanes();
        confirmCard.showCard (request.title, request.message, request.confirmLabel, request.cancelLabel);
        repaint();
    }
    [[nodiscard]] bool confirmOpen() const noexcept { return confirmCard.isVisible(); }
    [[nodiscard]] const gc::String& openConfirmKey() const noexcept { return openConfirmKey_; }
    [[nodiscard]] gc::Rect<int> confirmCardBounds() const { return confirmCard.getBounds(); }
    [[nodiscard]] const ConfirmCard& confirmCardView() const noexcept { return confirmCard; }

    //==========================================================================
    // gc::Component
    //==========================================================================
    void paint (gc::Graphics& g) override;
    void resized() override;

    void mouseDown (const gc::MouseEvent& event) override
    {
        if (! event.mods.isLeftButtonDown())
            return;
        // Story 23: the manual overlay covers the tabs/transport while open;
        // the overlay child receives the taps itself (topmost child), and this
        // guard is the second lock so nothing beneath ever fires. Story 35:
        // the same lock for the project browser overlay.
        if (manualPane.isVisible() || projectPane.isVisible() || confirmCard.isVisible())
            return;
        const auto position = event.position.toInt();

        // The transport strip's buttons.
        for (const auto button : { TransportButton::play, TransportButton::stop, TransportButton::record,
                                   TransportButton::quantise, TransportButton::undo, TransportButton::metronome })
            if (transportButtonCell (button).contains (position))
            {
                switch (button)
                {
                    case TransportButton::play:
                        listener.mainViewPlayPressed();
                        return;
                    case TransportButton::stop:
                        // Stop preserves the playhead (AD-4 - the transport
                        // position is the only time authority). So a Stop tap
                        // while ALREADY stopped is the one-gesture rewind:
                        // locate to bar 0. Judged from rendered telemetry
                        // (`transport.playing`), the same source the button's
                        // paint uses.
                        if (! transport.playing)
                            listener.mainViewLocateRequested (0);
                        else
                            listener.mainViewStopPressed();
                        return;
                    case TransportButton::record:
                    {
                        // Story 18 (AD-21): while the output is playback-only
                        // the tap forwards the ARM target (the engine refuses
                        // with its visible reason) but never flips the
                        // commanded overlay — the mode owns the disarm.
                        if (transport.playbackOnly)
                        {
                            listener.mainViewRecordSet (true);
                            return;
                        }
                        // The explicit target derives from what this view last
                        // COMMANDED (the loopback-1 discipline) — never from
                        // the possibly-stale rendered telemetry, so a double
                        // tap inside the in-flight window still alternates.
                        const bool arm = ! commandedRecordArm;
                        listener.mainViewRecordSet (arm);
                        commandedRecordArm = arm;
                        return;
                    }
                    case TransportButton::quantise:
                        // The Q drawer's visibility is UI-transient (AD-24):
                        // a layout reflow only, nothing restarts.
                        openDrawer = openDrawer == Drawer::quantise ? Drawer::none : Drawer::quantise;
                        layoutPanes();
                        repaint();
                        return;
                    case TransportButton::undo:
                        // Story 29 (Epic 2 W1, D29-b): the Undo cell fires on
                        // release; a press held to kHoldGestureMs fires one
                        // redo instead (the timer's callback). Undo cannot
                        // stay on press or a hold would undo then redo.
                        undoPressArmed = true;
                        undoHoldFired = false;
                        undoPressStart = event.position;
                        startTimer (gc::core::kHoldGestureMs);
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

        // The tempo cell (2026-12-05): a visible button left of the transport
        // buttons. A tap toggles the tempo drawer (UI-transient — a layout
        // reflow only, nothing restarts; the two drawers are exclusive).
        if (tempoCellBounds().contains (position))
        {
            openDrawer = openDrawer == Drawer::tempo ? Drawer::none : Drawer::tempo;
            layoutPanes();
            repaint();
            return;
        }

        // The tempo drawer's cells: -10 / -1 / +1 / +10 BPM, ONE undoable
        // SetTempoCommand per tap (the shell derives the target from its doc
        // mirror through the core's ONE nudge rule; at a bound the move is
        // inert — the cell paints dimmed).
        if (openDrawer == Drawer::tempo)
        {
            static constexpr int deltas[tempoDrawerCellsCount] = {
                -gc::core::kTempoNudgeCoarseMilliBpm, -gc::core::kTempoNudgeFineMilliBpm,
                gc::core::kTempoNudgeFineMilliBpm, gc::core::kTempoNudgeCoarseMilliBpm
            };
            for (int i = 0; i < tempoDrawerCellsCount; ++i)
                if (tempoDrawerCell (i).contains (position))
                {
                    if (gc::core::nudgedTempoMilliBpm (transport.tempoMilliBpm, deltas[i]) == transport.tempoMilliBpm)
                        return;   // at the bound: inert (the paint says so)
                    listener.mainViewTempoNudged (deltas[i]);
                    return;
                }
        }

        // The Q drawer's cells (story 10): the two drag cells arm; the toggle
        // and quantise-now are taps (the same commands the Sequencer card
        // issues — the doc value is the one home).
        if (openDrawer == Drawer::quantise)
        {
            if (drawerCountInCell().contains (position))
            {
                armDrawerDrag (DrawerDrag::countIn, event.position, transport.countInBars);
                return;
            }
            if (drawerStrengthCell().contains (position))
            {
                armDrawerDrag (DrawerDrag::strength, event.position, transport.quantiseStrength);
                return;
            }
            if (drawerRepeatCell().contains (position))
            {
                // The explicit target derives from the OPPOSITE of what this
                // view last COMMANDED (the loopback-1 discipline) — a tap on
                // an enabled repeat disables it.
                const bool enable = ! commandedNoteRepeat;
                listener.mainViewNoteRepeatSet (enable);
                commandedNoteRepeat = enable;
                return;
            }
            if (drawerQuantiseNowCell().contains (position))
            {
                listener.mainViewQuantiseNow();
                return;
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

    // Story 10: the drawer's drag cells preview locally and commit exactly ONE
    // command on release (AD-10: one command per gesture; the Sequencer card's
    // identical discipline).
    void mouseDrag (const gc::MouseEvent& event) override
    {
        // Story 29 QA: a press-and-hold on Undo is cancelled as soon as the
        // pointer leaves the cell or the press slop, so a finger roll cannot
        // fire a redo the release would have cancelled.
        if (undoPressArmed && ! undoHoldFired)
        {
            const bool insideCell = transportButtonCell (TransportButton::undo)
                                        .contains (event.position.toInt());
            const bool withinSlop = event.position.getDistanceFrom (undoPressStart) <= pressSlopPx;
            if (! insideCell || ! withinSlop)
            {
                stopTimer();
                undoPressArmed = false;
                repaint();
            }
        }
        if (drawerDrag == DrawerDrag::none)
            return;
        const auto dy = drawerDragStart.getY() - event.position.getY();   // up increases
        if (drawerDrag == DrawerDrag::countIn)
            drawerPreview = gc::clamp (gc::core::kMinCountInBars, gc::core::kMaxCountInBars,
                                          drawerDragStartValue + (int) (dy / 16.0f + 0.5f));
        else
            drawerPreview = gc::clamp (gc::core::kMinQuantiseStrength, gc::core::kMaxQuantiseStrength,
                                          drawerDragStartValue + (int) (dy / 2.0f + 0.5f));
        repaint();
    }

    void visibilityChanged() override
    {
        // A hidden view must never keep an armed Undo hold timer alive.
        if (! isVisible() && undoPressArmed)
        {
            stopTimer();
            undoPressArmed = false;
            undoHoldFired = false;
        }
    }

    void mouseUp (const gc::MouseEvent& event) override
    {
        // Story 29 (Epic 2 W1, D29-b): released within the Undo cell and the
        // press slop before the hold fired = one undo; released after the hold
        // fired, outside the cell, or too far away = nothing (cancelled).
        if (undoPressArmed)
        {
            stopTimer();
            const bool insideCell = transportButtonCell (TransportButton::undo)
                                        .contains (event.position.toInt());
            const bool withinSlop = event.position.getDistanceFrom (undoPressStart) <= pressSlopPx;
            const bool fireUndo = ! undoHoldFired && insideCell && withinSlop;
            undoPressArmed = false;
            undoHoldFired = false;
            if (fireUndo)
                listener.mainViewUndoPressed();
            repaint();
            return;
        }
        const DrawerDrag kind = drawerDrag;
        if (kind == DrawerDrag::none)
            return;
        mouseDrag (event);   // the last position may not have produced a drag event
        const int value = drawerPreview;
        drawerDrag = DrawerDrag::none;
        drawerPreview = 0;
        if (kind == DrawerDrag::countIn)
        {
            if (value != transport.countInBars)
                listener.mainViewCountInSet (value);
        }
        else if (value != transport.quantiseStrength)
            listener.mainViewQuantiseStrengthSet (value);
        repaint();
    }

private:
    // The whole strip/tab layout's bounds: the component minus the OS's
    // reserved bottom area (the Android taskbar / navigation bar; 0 on
    // Windows). Everything below (tab bar, transport, drawers, panes) uses
    // this, so the 44 dp tab targets are never under the system overlay.
    [[nodiscard]] gc::Rect<int> appBounds() const
    {
        return getLocalBounds().withTrimmedTop (safeAreaTop).withTrimmedBottom (safeAreaBottom);
    }

    enum class TransportButton { play, stop, record, quantise, undo, metronome };
    // The drawers off the transport strip (mutually exclusive, one row each).
    enum class Drawer { none, quantise, tempo };
    // Story 10: the Q drawer's running drag kinds.
    enum class DrawerDrag { none, countIn, strength };

    // Story 17: the Mixer's content is taller than the pane; the viewport is
    // the only scroller and it never scrolls horizontally.
    void fitMixerToViewport()
    {
        const int w = gc::maxOf (1, mixerViewport.getMaximumVisibleWidth());
        const int h = gc::maxOf (mixerViewport.getMaximumVisibleHeight(), mixer.contentHeight());
        if (mixer.getWidth() != w || mixer.getHeight() != h)
            mixer.setSize (w, h);
    }

    // Story 32.1: the Program editor's content height drives the viewport's
    // viewed component size; the second pass catches the scrollbar appearing
    // (which shrinks the visible width by 44 px).
    void fitProgramToViewport()
    {
        for (int pass = 0; pass < 2; ++pass)
        {
            const int w = gc::maxOf (1, programViewport.getMaximumVisibleWidth());
            const int h = gc::maxOf (programViewport.getMaximumVisibleHeight(), programEditor.contentHeight());
            if (programEditor.getWidth() == w && programEditor.getHeight() == h)
                break;
            programEditor.setSize (w, h);
        }
        // The editor's visible portion (the viewport clip) positions its
        // assign picker so its caption and CANCEL stay on screen when the
        // content is scrolled (story 32 QA).
        programEditor.setVisibleArea (programViewport.getViewArea());
    }

    void applyDensityForWidth()
    {
        const bool shouldBeCompact = getWidth() < Mixer::Geometry::expandedMinWidth;
        if (shouldBeCompact == compactDensity)
            return;
        compactDensity = shouldBeCompact;
        mixer.setCompact (shouldBeCompact);
    }

    void layoutPanes()
    {
        auto bounds = appBounds();
        if (bounds.isEmpty())
            return;

        // The pane area above the transport strip (plus the Q drawer while
        // open — a layout reflow only, nothing restarts) and the tab bar; the
        // transport sits above the tabs and never moves (the framework's
        // contract; the cover-screen placement is story 17's refinement).
        auto pane = bounds.withTrimmedBottom (stripBlockHeight() + tabBarH + (openDrawer != Drawer::none ? drawerH : 0)
                                              + (transport.playbackOnly ? warningH : 0));

        const bool widePerform = getWidth() >= minInspectorWidth;
        if (tabIndex == Tab::perform)
        {
            // Wide: the shared ProgramEditor rides beside the pad grid (the
            // inspector when width allows). Narrow: the pad grid alone — the
            // cover screen reaches the editor through the Program tab (a
            // painted program peek shows under the grid).
            if (widePerform)
            {
                auto editorArea = pane.removeFromRight (gc::minOf (520, pane.getWidth() / 2));
                programViewport.setBounds (editorArea.reduced (4));
                fitProgramToViewport();
                padGrid.setBounds (pane.reduced (4));
            }
            else
            {
                // Laid out while hidden (the old path): the editor is owned by
                // programViewport, so its size is always fitProgramToViewport()'s
                // to set once the viewport has bounds - never setBounds here.
                // The painted program peek occupies the pane's bottom 22 px -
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
        else if (tabIndex == Tab::mix)
        {
            // Story 17 (DG1): the shared Mixer pane inside the vertical-only
            // viewport (the compact rows + master + insert card scroll; the
            // width is always the pane's — no horizontal scroll).
            mixerViewport.setBounds (pane.reduced (4));
            fitMixerToViewport();
        }
        else if (tabIndex == Tab::session)
        {
            sessionGrid.setBounds (pane.reduced (4));   // story 14: the shared SessionGrid pane
        }
        else if (tabIndex == Tab::arrange)
        {
            arrangeTimeline.setBounds (pane.reduced (4));   // story 14: the shared ArrangeTimeline pane
        }
        else if (tabIndex == Tab::library)
        {
            libraryPane.setBounds (pane.reduced (4));   // story 11: the shared LibraryPane + SampleEditor
        }
        else
        {
            programViewport.setBounds (pane.reduced (4));
            fitProgramToViewport();
            padGrid.setBounds (pane.reduced (4));
        }

        padGrid.setVisible (tabIndex == Tab::perform);
        programViewport.setVisible (tabIndex == Tab::program || (tabIndex == Tab::perform && widePerform));
        sequencer.setVisible (tabIndex == Tab::steps);
        mixerViewport.setVisible (tabIndex == Tab::mix);
        libraryPane.setVisible (tabIndex == Tab::library);
        sessionGrid.setVisible (tabIndex == Tab::session);   // story 14
        arrangeTimeline.setVisible (tabIndex == Tab::arrange);   // story 14

        // Story 23: the manual overlay covers the pane, the transport strip and
        // the tab bar, but stops above the playback-only warning band so the
        // persistent timing warning is never hidden (the honesty rule). The
        // band sits ABOVE the transport strip (warningBounds), so the overlay's
        // bottom is the band's top: appBounds minus the tab bar, the transport
        // strip and the band itself. (MainView::mouseDown still blocks the
        // transport and tabs that stay visible below the band while open.)
        manualPane.setBounds (appBounds().withTrimmedBottom (transport.playbackOnly
                                                                 ? warningH + stripBlockHeight() + tabBarH
                                                                 : 0));
        // Story 35 (D35-b): the project browser overlay follows the manual's
        // rule: covers the pane, strip and tabs, stops above the warning band.
        projectPane.setBounds (appBounds().withTrimmedBottom (transport.playbackOnly
                                                                  ? warningH + stripBlockHeight() + tabBarH
                                                                  : 0));
        // Story 48: the confirmation card covers the same area (the pane, the
        // strip and the tabs; never the playback-only warning band).
        confirmCard.setBounds (appBounds().withTrimmedBottom (transport.playbackOnly
                                                                  ? warningH + stripBlockHeight() + tabBarH
                                                                  : 0));
    }

    // Story 23: the manual overlay's open/close. Opening closes any strip
    // drawer (one overlay at a time) and shows the contents list unless a
    // chapter is already being read; closing returns to the tab unchanged.
    // Nothing here touches the engine, the doc or undo state (AD-24).
    void openManual()
    {
        openDrawer = Drawer::none;
        drawerDrag = DrawerDrag::none;
        if (projectPane.isVisible())
            closeProjects();
        if (manualPane.currentChapter() < 0)
            manualPane.showContents();
        manualPane.setVisible (true);
        manualPane.toFront (false);
        layoutPanes();
        repaint();
    }

    void closeManual()
    {
        if (! manualPane.isVisible())
            return;
        manualPane.setVisible (false);
        repaint();
    }

    // Story 35 (D35-b): the project browser overlay's open/close - mirrors
    // the manual's one-overlay-at-a-time rule (opening closes a strip drawer
    // and any open manual). It issues nothing itself (AD-24).
    void openProjects()
    {
        openDrawer = Drawer::none;
        drawerDrag = DrawerDrag::none;
        if (manualPane.isVisible())
            closeManual();
        projectPane.setVisible (true);
        projectPane.toFront (false);
        if (manualPane.isVisible())
            manualPane.toFront (false);
        layoutPanes();
        repaint();
    }

    void closeProjects()
    {
        if (! projectPane.isVisible())
            return;
        projectPane.setVisible (false);
        repaint();
    }

    // Story 48: the confirmation card's outcome hides the card and forwards
    // the key and the decision to the shell (nothing is issued here, AD-24).
    void confirmCardChosen (bool confirmed) override
    {
        const gc::String key = openConfirmKey_;
        openConfirmKey_ = {};
        confirmCard.hideCard();
        repaint();
        if (key.isNotEmpty())
            listener.mainViewConfirmChosen (key, confirmed);
    }

    [[nodiscard]] gc::Rect<int> tabCell (int index) const
    {
        auto bar = appBounds().removeFromBottom (tabBarH);
        const int cellW = bar.getWidth() / tabCount;
        return bar.removeFromLeft (cellW * (index + 1)).removeFromRight (cellW).reduced (1, 1);
    }

    [[nodiscard]] gc::Rect<int> transportButtonCell (TransportButton button) const
    {
        // Story 10: six buttons (play, stop, record, Q, undo, click) at the
        // shared button-width constant — every cell clears the 44 dp touch
        // target and the strip never overflows the width (no horizontal
        // scroll anywhere; the cover-screen data density is story 17's).
        auto cells = appBounds().withTrimmedBottom (tabBarH).removeFromBottom (transportH)
                         .removeFromRight (6 * gc::core::kTransportStripButtonWidth + 8);
        int index = 0;
        switch (button)
        {
            case TransportButton::play:      index = 0; break;
            case TransportButton::stop:      index = 1; break;
            case TransportButton::record:    index = 2; break;
            case TransportButton::quantise:  index = 3; break;
            case TransportButton::undo:      index = 4; break;
            case TransportButton::metronome: index = 5; break;
        }
        return cells.removeFromLeft (gc::core::kTransportStripButtonWidth * (index + 1))
                        .removeFromRight (gc::core::kTransportStripButtonWidth)
                        .reduced (2, 4);
    }

    // Story 10: the Q drawer's compact settings row (count-in bars, quantise
    // strength, note-repeat toggle, quantise-now — the same commands the
    // Sequencer card issues). Pinned above the transport strip while open;
    // every cell clears the 44 dp touch target.
    static constexpr int drawerCellsCount = 4;

    [[nodiscard]] gc::Rect<int> drawerCellRect (int index) const
    {
        const auto row = appBounds().withTrimmedBottom (tabBarH + stripBlockHeight())
                             .removeFromBottom (drawerH)
                             .reduced (6, 2);
        const int cellW = gc::maxOf (44, (row.getWidth() - (drawerCellsCount - 1) * 4) / drawerCellsCount);
        return { row.getX() + index * (cellW + 4), row.getY(), cellW, row.getHeight() };
    }

    [[nodiscard]] gc::Rect<int> drawerCountInCell() const { return drawerCellRect (0); }
    [[nodiscard]] gc::Rect<int> drawerStrengthCell() const { return drawerCellRect (1); }
    [[nodiscard]] gc::Rect<int> drawerRepeatCell() const { return drawerCellRect (2); }
    [[nodiscard]] gc::Rect<int> drawerQuantiseNowCell() const { return drawerCellRect (3); }

    void armDrawerDrag (DrawerDrag kind, gc::Point<float> position, int startValue)
    {
        drawerDrag = kind;
        drawerDragStart = position;
        drawerDragStartValue = startValue;
        drawerPreview = startValue;
        repaint();
    }

    // The tempo cell + drawer (2026-12-05). Wide: a 96 x 64 button at the
    // strip's left, the data text follows it. Narrow (cover widths): the cell
    // is the strip's lower-left region, 44 px tall — the only honest place a
    // 44 dp target fits left of the six buttons.
    static constexpr int tempoWideMinWidth = 596;
    static constexpr int tempoCellW = 96;
    static constexpr int tempoDrawerCellsCount = 4;

    [[nodiscard]] gc::Rect<int> tempoCellBoundsImpl() const
    {
        const auto strip = appBounds().withTrimmedBottom (tabBarH).removeFromBottom (transportH);
        if (getWidth() >= tempoWideMinWidth)
            return { strip.getX() + 4, strip.getY() + 4, tempoCellW, transportH - 8 };
        const int rightReserve = 6 * gc::core::kTransportStripButtonWidth + 8;
        const int w = gc::maxOf (44, strip.getWidth() - rightReserve - 8);
        return { strip.getX() + 4, strip.getBottom() - 44, w, 44 };
    }

    [[nodiscard]] gc::Rect<int> tempoDrawerCellImpl (int index) const
    {
        const auto row = appBounds().withTrimmedBottom (tabBarH + stripBlockHeight())
                             .removeFromBottom (drawerH)
                             .reduced (6, 2);
        const int cellW = gc::maxOf (44, (row.getWidth() - (tempoDrawerCellsCount - 1) * 4) / tempoDrawerCellsCount);
        return { row.getX() + index * (cellW + 4), row.getY(), cellW, row.getHeight() };
    }

    static constexpr int transportH = 72;   // two data lines; the buttons clear 44 px
    // Story 29 (Epic 2 W1): the Undo release slop (matches Sequencer::Geometry::tapSlopPx).
    static constexpr float pressSlopPx = 10.0f;
    // Story 28.2 (Epic 1 retro A14, layout L1): a 24 px status line opens the
    // transport stack at every width; the whole strip block is statusH +
    // transportH (the buttons and tempo cell stay in the bottom 72 px row).
    static constexpr int statusH = 24;
    [[nodiscard]] static constexpr int stripBlockHeight() noexcept { return statusH + transportH; }
    static constexpr int tabBarH = 48;      // the seven tabs clear 44 dp
    static constexpr int drawerH = 48;      // the Q drawer's compact row (≥ 44 dp)
    static constexpr int warningH = 26;     // story 18: the persistent playback-only warning band

    // Story 29 (Epic 2 W1): the Undo hold timer's callback - the same body as
    // the public triggerUndoHold() test seam.
    void timerCallback() override { triggerUndoHold(); }

    Listener& listener;
    TransportState transport {};
    // Story 29: the Undo press-and-hold state (see mouseDown/mouseUp/timerCallback).
    bool undoPressArmed = false;
    bool undoHoldFired = false;
    gc::Point<float> undoPressStart;
    bool commandedMetro = false;        // the metronome's commanded overlay (loopback-1)
    bool commandedRecordArm = false;    // story 10: the record button's commanded overlay (loopback-1)
    bool commandedNoteRepeat = false;   // story 10: the note-repeat toggle's commanded overlay (loopback-1)
    Drawer openDrawer = Drawer::none;    // UI-transient: which strip drawer is open
    int safeAreaTop = 0;                 // the OS's reserved top area (Android status bar); 0 elsewhere
    int safeAreaBottom = 0;              // the OS's reserved bottom area (Android); 0 elsewhere
    DrawerDrag drawerDrag = DrawerDrag::none;
    gc::Point<float> drawerDragStart;
    int drawerDragStartValue = 0;
    int drawerPreview = 0;
    Tab tabIndex = Tab::perform;   // UI-transient

    PadGrid padGrid;               // the Perform pane
    ProgramEditor programEditor;   // the Program pane (+ the wide inspector)
    gc::Viewport programViewport;  // story 32: the Program pane's vertical-only host
    Sequencer sequencer;           // story 9: the Steps pane (CAP-8 + the step lane)
    Mixer mixer;                   // story 13: the Mix pane (CAP-12)
    gc::Viewport mixerViewport;  // story 17: the Mix pane's vertical-only host
    bool compactDensity = false;   // story 17: width-derived (see setCompactMode)
    LibraryPane libraryPane;       // story 11: the Library pane (CAP-3 + the CAP-2 surface)
    SessionGrid sessionGrid;       // story 14: the Session pane (CAP-10)
    ArrangeTimeline arrangeTimeline;   // story 14: the Arrange pane (CAP-10's capture/playback)
    ProjectPane projectPane;       // story 35: the project browser overlay (last-but-one; manual stays topmost)
    ManualPane manualPane;         // story 23: the user manual overlay (topmost child)
    ConfirmCard confirmCard;       // story 48: the shared confirmation card (topmost overlay)
    gc::String openConfirmKey_;    // story 48: which confirmation is showing

    GC_DECLARE_NON_COPYABLE (MainView)
};
} // namespace gc::ui

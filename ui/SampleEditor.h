#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include <cstdint>
#include <vector>

#include "Constants.h"
#include "ui/MultiTouchGuard.h"
#include "ui/AssignPane.h"   // PadUiColours — the shared tokens (§2)
#include "base/String.h"
#include "base/StringArray.h"
#include "base/Math.h"

namespace gc::ui
{
//==============================================================================
// Story 11 (CAP-3): the sample editor — the LibraryPane's trim/normalise/assign
// surface (ui-framework §3 extended in the shared ui/ tree, AD-1: one
// component, both shells host it; no shell fork). The owner's flow —
// record → trim → normalise → assign in one flow on one surface.
//
// The editor renders ONE entry (the shell's feed) and owns the session's
// in/out handles and the assign chooser as UI-TRANSIENT state (AD-24: the
// editor selection, in/out handles and BACK stack are never engine state,
// never persisted).
//
// Gestures (AD-10 discipline):
//   * the in/out handles drag locally (a preview — nothing is committed during
//     the drag); the TRIM tap commits exactly ONE trim request — and an
//     unchanged (full-range) trim commits nothing, an inverted (in >= out)
//     trim refuses naming the bounds;
//   * NORMALISE commits exactly ONE normalise request (the mint's fixed
//     −1 dBFS target is the core's constant — no target control here);
//   * BACK hands one back-step request to the pane (which owns the mint chain);
//   * the assign chooser (the INVERSE of AssignPane: pad TARGET, not sample
//     target — a new small component, not a fork of PadGrid) commits exactly
//     ONE assign request per pad tap;
//   * the audition tap toggles the TRIG/STOP target (the loopback-1 overlay —
//     the tap derives from what this editor last COMMANDED, never from stale
//     telemetry).
//
// Tokens only (§2/§5): every colour reads PadUiColours (amber Accent on the
// active/selected controls; the RT teal is RESERVED for RT telemetry and never
// used here — the capture card's numbers are recorder state). Numbers (frames,
// rate, duration) render in the mono face. Every interactive control clears
// the 44 dp touch target; nothing scrolls horizontally.
//==============================================================================
class SampleEditor final : public juce::Component
{
public:
    // One waveform peak bucket (the shell's readPeaks feed shape).
    struct Peak
    {
        float minV = 0.0f;
        float maxV = 0.0f;
    };

    // Story 37 (D37-b): the waveform's visible window. framesPerPx is
    // frames per screen pixel (at fit it is entry.lengthSamples / width).
    struct Zoom
    {
        double firstFrame = 0.0;
        double framesPerPx = 0.0;
    };

    // Story 37 (D37-b): one frame is at most 8 px wide at the tightest zoom.
    static constexpr double kEditorMaxZoomPxPerFrame = 8.0;

    class Listener
    {
    public:
        virtual ~Listener() = default;
        // The TRIM tap's commit-once: the dragged range in FRAMES at the
        // entry's stored rate. Never called for a full-range (unchanged) trim
        // or an inverted range.
        virtual void editorTrimRequested (std::int64_t inFrame, std::int64_t outFrame) = 0;
        virtual void editorNormaliseRequested() = 0;
        virtual void editorBackRequested() = 0;
        virtual void editorAssignChosen (int bank, int pad) = 0;
        virtual void editorAuditionSet (bool play) = 0;
        // Story 15 (D9/CAP-3's ledgered leg): the chooser's TRACK target —
        // ONE AddRegionCommand in the shell (a region at the playhead's bar,
        // whole-source trim, loop off). The shell maps the tap's track id.
        virtual void editorAssignTrackChosen (std::int64_t trackId) = 0;
    };

    explicit SampleEditor (Listener& listenerIn)
        : listener (listenerIn)
    {
        setOpaque (true);
        setWantsKeyboardFocus (false);
    }

    //==========================================================================
    // The shell's feed (message thread; guarded repaints).
    //==========================================================================
    struct EntryFeed
    {
        bool open = false;              // false: the editor is closed (the list shows)
        gc::String hashHex;
        gc::String name;
        int sampleRate = 0;
        int channels = 0;
        std::int64_t lengthSamples = 0;
        std::vector<Peak> peaks;
    };

    void setEntry (const EntryFeed& feed)
    {
        const bool changed = feed.open != entry.open || feed.hashHex != entry.hashHex
                             || feed.name != entry.name || feed.sampleRate != entry.sampleRate
                             || feed.channels != entry.channels || feed.lengthSamples != entry.lengthSamples
                             || feed.peaks.size() != entry.peaks.size();
        if (! changed)
            return;
        entry = feed;
        // A new entry re-points the handles at the full range (the mint path
        // re-feeds a NEW hash; the pane's BACK re-point re-applies its saved
        // handles explicitly through setHandles).
        inFrame = 0;
        outFrame = entry.lengthSamples;
        refusal.clear();
        dragging = Drag::none;
        zoomFirst = 0.0;
        zoomSpan = 0.0;   // story 37: a new entry re-fits the waveform
        panStarted = false;
        bodyTapPending = false;
        showChooser = false;
        auditioning = false;
        pinchGuard.reset();
        handlePreviewActive = false;
        pendingStepper = {};
        repaint();
    }

    // The BACK re-point's handle restore (the pane owns the stack; the feed
    // alone resets handles on the hash change).
    void setHandles (std::int64_t in, std::int64_t out)
    {
        inFrame = gc::clamp (std::int64_t { 0 }, entry.lengthSamples, in);
        outFrame = gc::clamp (inFrame, entry.lengthSamples, out);
        repaint();
    }

    // The audition overlay's pane-side push (the overlay's ONE home is the
    // pane's hash; the editor renders it and never holds the truth).
    void setAuditioning (bool auditioningNow)
    {
        if (auditioning == auditioningNow)
            return;
        auditioning = auditioningNow;
        repaint();
    }

    //==========================================================================
    // Story 15 (D9): the chooser's TRACK targets — the shells feed the 8 doc
    // tracks (ids + names) beside the pad grid; a track tap is ONE assign
    // request (a region at the playhead's bar).
    //==========================================================================
    void setChooserTracks (const std::vector<std::int64_t>& trackIdsIn, const gc::StringArray& trackNamesIn)
    {
        chooserTrackIds = trackIdsIn;
        chooserTrackNames = trackNamesIn;
        repaint();
    }

    //==========================================================================
    // Queryable state for the headless tests (the component IS the surface the
    // I/O-matrix rows describe).
    //==========================================================================
    [[nodiscard]] std::int64_t getInFrame() const noexcept { return inFrame; }
    [[nodiscard]] std::int64_t getOutFrame() const noexcept { return outFrame; }
    [[nodiscard]] const gc::String& lastRefusal() const noexcept { return refusal; }
    [[nodiscard]] bool chooserOpen() const noexcept { return showChooser; }
    [[nodiscard]] bool isAuditioning() const noexcept { return auditioning; }
    [[nodiscard]] int selectedChooserBank() const noexcept { return chooserBank; }
    // Story 37: the visible window (fit = firstFrame 0, framesPerPx =
    // lengthSamples / wave width), the readout text, and the frame/x mapping
    // through the visible window (public for the headless tests).
    [[nodiscard]] Zoom zoom() const;
    [[nodiscard]] std::int64_t frameAtX (int x) const;
    [[nodiscard]] int xAtFrame (std::int64_t frame) const;
    // Story 37 (D37-d): pure readout formatting - mm:ss.mmm from frames at
    // the entry's stored sample rate, and the full info line.
    [[nodiscard]] static gc::String formatFrames (std::int64_t frames, int sampleRate);
    [[nodiscard]] static gc::String metaText (int channels, int sampleRate, std::int64_t lengthSamples);
    [[nodiscard]] gc::String infoLineText() const;

    //==========================================================================
    // Geometry (public so the headless tests can assert the 44 dp floor and
    // drive the gestures by position without mirroring the formulas).
    //==========================================================================
    [[nodiscard]] juce::Rectangle<int> titleBounds() const
    {
        return getLocalBounds().removeFromTop (26).reduced (8, 0);
    }
    [[nodiscard]] juce::Rectangle<int> waveBounds() const
    {
        return getLocalBounds().withTrimmedTop (30).removeFromTop (gc::maxOf (80, getHeight() / 3)).reduced (8, 2);
    }
    [[nodiscard]] juce::Rectangle<int> infoBounds() const
    {
        return getLocalBounds().withTrimmedTop (30 + gc::maxOf (80, getHeight() / 3) + 2).removeFromTop (20).reduced (8, 0);
    }
    [[nodiscard]] bool buttonsWrapped() const noexcept { return getWidth() < 560; }
    [[nodiscard]] juce::Rectangle<int> buttonRowBounds() const
    {
        return getLocalBounds().removeFromBottom (bottomButtonsHeight()).reduced (8, 4).removeFromTop (48);
    }
    [[nodiscard]] juce::Rectangle<int> buttonRow2Bounds() const
    {
        const auto row = buttonRowBounds();
        return row.withY (row.getBottom() + 4);
    }
    [[nodiscard]] juce::Rectangle<int> chooserBounds() const
    {
        // Above the button row when open: the track row (story 15) + the bank
        // row + the 4x4 grid.
        return getLocalBounds().removeFromBottom (bottomButtonsHeight() + chooserHeight())
                                  .removeFromTop (chooserHeight())
                                  .reduced (8, 4);
    }
    // Story 37 (D37-d): the four stepper cells in a 44 px row under the info
    // readout (IN -, IN +, OUT -, OUT +; 64 px wide each).
    [[nodiscard]] juce::Rectangle<int> stepperRowBounds() const
    {
        const int top = infoBounds().getBottom() + 2;
        return { 8, top, gc::maxOf (0, getWidth() - 16), 44 };
    }
    [[nodiscard]] juce::Rectangle<int> stepperCell (int index) const
    {
        const auto row = stepperRowBounds();
        return { row.getX() + index * (64 + 4), row.getY(), 64, row.getHeight() };
    }
    [[nodiscard]] juce::Rectangle<int> inMinusCell() const { return stepperCell (0); }
    [[nodiscard]] juce::Rectangle<int> inPlusCell() const { return stepperCell (1); }
    [[nodiscard]] juce::Rectangle<int> outMinusCell() const { return stepperCell (2); }
    [[nodiscard]] juce::Rectangle<int> outPlusCell() const { return stepperCell (3); }
    [[nodiscard]] juce::Rectangle<int> trimCell() const    { return buttonRowBounds().removeFromLeft (88).reduced (2, 2); }
    [[nodiscard]] juce::Rectangle<int> normCell() const    { return buttonRowBounds().withTrimmedLeft (88).removeFromLeft (88).reduced (2, 2); }
    [[nodiscard]] juce::Rectangle<int> backCell() const    { return buttonRowBounds().withTrimmedLeft (176).removeFromLeft (72).reduced (2, 2); }
    [[nodiscard]] juce::Rectangle<int> auditionCell() const
    {
        return buttonsWrapped() ? buttonRow2Bounds().removeFromLeft (88).reduced (2, 2)
                                : buttonRowBounds().withTrimmedLeft (248).removeFromLeft (88).reduced (2, 2);
    }
    [[nodiscard]] juce::Rectangle<int> assignToggleCell() const
    {
        return buttonsWrapped() ? buttonRow2Bounds().withTrimmedLeft (88).removeFromLeft (88).reduced (2, 2)
                                : buttonRowBounds().withTrimmedLeft (336).removeFromLeft (88).reduced (2, 2);
    }
    // Story 15 (D9): the chooser's track row — the 8 doc tracks (every cell
    // clears 44 dp).
    [[nodiscard]] juce::Rectangle<int> chooserTrackRow() const
    {
        return chooserBounds().removeFromTop (44);
    }
    [[nodiscard]] juce::Rectangle<int> chooserTrackCell (int index) const
    {
        const auto row = chooserTrackRow();
        const int count = gc::maxOf (1, (int) chooserTrackIds.size());
        const int cellW = gc::maxOf (44, (row.getWidth() - (count - 1) * 4) / count);
        return { row.getX() + index * (cellW + 4), row.getY(), cellW, row.getHeight() };
    }
    [[nodiscard]] juce::Rectangle<int> chooserBankCell (int bank) const
    {
        const auto row = chooserBounds().withTrimmedTop (48).removeFromTop (44);
        const int cellW = gc::maxOf (44, (row.getWidth() - 7 * 4) / gc::core::kPadBanks);
        return { row.getX() + bank * (cellW + 4), row.getY(), cellW, row.getHeight() };
    }
    [[nodiscard]] juce::Rectangle<int> chooserPadCell (int bank, int pad) const
    {
        gc::ignoreUnused (bank);   // the grid shows the chooser's selected bank only
        // The compact 4x4 grid below the bank row; every cell clears 44 dp.
        const auto gridArea = chooserBounds().withTrimmedTop (96);
        const int cellW = gc::maxOf (44, (gridArea.getWidth() - 3 * 4) / 4);
        const int cellH = gc::maxOf (44, (gridArea.getHeight() - 3 * 4) / 4);
        const int col = pad % 4;
        const int row = pad / 4;
        return { gridArea.getX() + col * (cellW + 4), gridArea.getY() + row * (cellH + 4), cellW, cellH };
    }

    //==========================================================================
    // juce::Component
    //==========================================================================
    void paint (juce::Graphics& g) override;
    void resized() override;

    void mouseDown (const juce::MouseEvent& event) override;
    void mouseDrag (const juce::MouseEvent& event) override;
    void mouseUp (const juce::MouseEvent& event) override;
    // Story 37 (D37-b): pinch zoom on the waveform (the story-9a pattern -
    // the frame under the fingers stays under them).
    void mouseMagnify (const juce::MouseEvent& event, float scaleFactor) override;
    void visibilityChanged() override;

private:
    enum class Drag : int { none, in, out, pan };

    // Story 37: the handle grab radius (half the 44 dp touch floor) and the
    // pan slop a tap must exceed before it pans (D37-b).
    static constexpr int kHandleGrabPx = 22;
    static constexpr int kPanSlopPx = 3;

    // The chooser's height: the 48 px track row (story 15) + the 48 px
    // bank-row strip + four 44 px grid rows (every cell clears the 44 dp
    // floor).
    [[nodiscard]] static int chooserHeight() { return 48 + 48 + 4 * 44 + 12; }
    [[nodiscard]] int bottomButtonsHeight() const { return buttonsWrapped() ? 108 : 56; }
    [[nodiscard]] double minVisibleSpan() const;
    [[nodiscard]] std::int64_t stepFrames() const;
    void applyStepperIndex (int index);
    void cancelArmedPreview()
    {
        if (handlePreviewActive)
        {
            inFrame = handlePreviewIn;
            outFrame = handlePreviewOut;
            handlePreviewActive = false;
        }
        dragging = Drag::none;
        panStarted = false;
        bodyTapPending = false;
        pendingStepper = {};
    }

    Listener& listener;
    EntryFeed entry;

    // Story 15 (D9): the chooser's track targets (the shells' feed).
    std::vector<std::int64_t> chooserTrackIds;
    gc::StringArray chooserTrackNames;

    std::int64_t inFrame = 0;      // UI-transient handles (AD-24)
    std::int64_t outFrame = 0;
    Drag dragging = Drag::none;
    // Story 37 (D37-b): UI-transient zoom/pan (AD-24) — span 0 = fit; a
    // gesture never changes the handles except a handle drag and never
    // commits (TRIM is the only commit).
    double zoomFirst = 0.0;
    double zoomSpan = 0.0;
    int panDownX = 0;
    int panLastX = 0;
    bool panStarted = false;
    bool bodyTapPending = false;
    // 2026-12-25 (F166 hands-check): a two-finger touch pinch cancels the armed
    // pointer gesture and swallows the pointer stream; the shell bridge's
    // mouseMagnify owns the zoom (see ui/MultiTouchGuard.h).
    // Story 37 QA: a stepper commits on RELEASE inside its cell (a pinch or a
    // drag starting on the cell changes nothing); a handle grab snapshots the
    // pair so a pinch cancels the preview back to the prior trim range.
    struct PendingStepper
    {
        bool valid = false;
        int index = -1;
        juce::Point<float> start;
    };
    PendingStepper pendingStepper {};
    bool handlePreviewActive = false;
    std::int64_t handlePreviewIn = 0;
    std::int64_t handlePreviewOut = 0;
    MultiTouchGuard pinchGuard;
    bool showChooser = false;
    bool auditioning = false;      // the commanded overlay (loopback-1)
    int chooserBank = 0;
    gc::String refusal;          // the visible reason (transient, replaced on the next gesture)

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SampleEditor)
};
} // namespace gc::ui

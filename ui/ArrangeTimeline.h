#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include <array>
#include <cstdint>
#include <vector>

#include "Constants.h"
#include "engine/Telemetry.h"
#include "project/ProjectDoc.h"
#include "ui/AssignPane.h"   // PadUiColours — the shared tokens (|2)
#include "base/String.h"
#include "base/StringArray.h"
#include "base/Math.h"
#include "ToolkitTextBridge.h"

namespace gc::ui
{
//==============================================================================
// Story 14 (AD-1/UI-framework |3): the shared ArrangeTimeline — the Arrange
// tab's one pane (no shell fork; both shells host it). The numbered bar
// ruler, the 8 track lanes (track colour + name from the shells' tracks
// mirror), the clip spans coloured by track colour with the clip name, the
// playhead (telemetry — AD-4), the arrangement-play toggle and the capture
// state. No loop brace and no arrangement loop until the transport loops
// (D6); no Export card here (story 16).
//
// Story 15 (CAP-11/D7): the OVERVIEW gains the audio regions — regions draw
// as track-coloured blocks with the name and a bounded 64-bucket waveform
// from the shells' peak cache (the story-11 readPeaks path; no decode on the
// UI thread), plus the per-track stream-state chips (the honest feed, D12).
// Gestures: tap a region selects it and opens the REGION CARD (the
// SessionGrid editor-card precedent — the precise editor, because a 1-bar
// region is 1-3 px wide on the 256-bar overview); drag a region moves it
// (whole bars); the selected region's remove zone removes. The card owns
// name, lengthBars, trim in/out handles on a wide waveform strip, fade
// in/out handles, loop toggle and remove — each gesture is exactly ONE
// undoable SetRegionCommand (the shell builds it; an unchanged gesture
// commits nothing). The timeline fits ALL kMaxArrangementBars across the
// width — no horizontal scroll anywhere (|5; story 24: the lanes scroll
// vertically inside a viewport that ends above an open card).
//
// Story 16 (CAP-13/AD-16): the EXPORT CARD lives inside this pane (ui-framework
// |1 — export is not a tab). A header toggle opens the card overlay: mix or
// stems, 16/24-bit, 44.1/48 kHz, EXPORT, and the shell's busy/progress/result
// line. The card commits nothing; the shell opens the platform's destination
// picker and drives the exporter (the choice is UI-transient, the pane's).
//==============================================================================
class ArrangeTimeline final : public juce::Component
{
public:
    class Listener
    {
    public:
        virtual ~Listener() = default;

        // The ONE SetSpanCommand per gesture, before/after span records (the
        // shell builds the command; unchanged gestures commit nothing).
        virtual void arrangeSpanPlace (std::int64_t clipId, int startBar, int endBar) = 0;
        virtual void arrangeSpanMove (const gc::core::project::ArrangementSpan& before, int startBar, int endBar) = 0;
        virtual void arrangeSpanResize (const gc::core::project::ArrangementSpan& before, int endBar) = 0;
        virtual void arrangeSpanRemove (const gc::core::project::ArrangementSpan& span) = 0;
        // The arrangement-play toggle (an explicit target state, D5).
        virtual void arrangePlaySet (bool enabled) = 0;

        // 2026-12-10: a tap on the bar ruler - the playhead goes to that bar
        // (the shell converts on the engine's integer grid and issues one
        // transport locate; no doc change, no undo entry).
        virtual void arrangeLocateRequested (int bar) = 0;

        //======================================================================
        // Story 15 (D7): the region gestures — each is exactly ONE undoable
        // command in the shell; an unchanged gesture never reaches here
        // (the pane filters the identity).
        //======================================================================
        // A tap on a region: selection + the card opens (UI-transient state).
        virtual void arrangeRegionSelected (std::int64_t regionId) = 0;
        // A whole-bar move (D2).
        virtual void arrangeRegionMove (const gc::core::project::AudioRegion& before, int newStartBar) = 0;
        // The remove zone (the selected region's left-edge cross).
        virtual void arrangeRegionRemove (const gc::core::project::AudioRegion& region) = 0;
        // One card gesture's commit (trim/fade/loop/length/name) — the
        // before/after whole regions.
        virtual void arrangeRegionEdit (const gc::core::project::AudioRegion& before,
                                        const gc::core::project::AudioRegion& after) = 0;

        //======================================================================
        // Story 16 (CAP-13/AD-16): the Export card's gestures. The shell opens
        // the platform's destination picker (a file for the mix, a directory
        // for stems), drives the exporter in bounded chunks, and reports the
        // busy/progress/result through the Feed. The choice is UI-transient.
        //======================================================================
        virtual void arrangeExportRequested (bool stems, int bitDepth, int sampleRateHz) = 0;
        virtual void arrangeExportCancelled() = 0;
    };

    // The one-home feed (message thread; guarded repaints).
    struct Feed
    {
        gc::core::engine::ArrangeFeed arrange {};
        // The lanes' order (the tracks mirror — ids + names).
        std::vector<std::int64_t> trackIds;
        gc::StringArray trackNames;
        // The clip list (the selected clip's lengthBars and the span names;
        // clipTracks runs parallel — the clip's trackId is the lane, D6).
        std::vector<std::int64_t> clipIds;
        gc::StringArray clipNames;
        std::vector<int> clipLengths;
        std::vector<std::int64_t> clipTracks;
        std::int64_t selectedClipId = 0;   // the last-touched session slot (UI-transient, AD-24)
        bool captureArmed = false;
        bool captureActive = false;
        // Story 15: the audio regions — the full records (the card's fields),
        // the bounded peak caches (the shells' readPeaks output), the per-bar
        // frame scale (the ONE bar grid — the card's domains) and the stream
        // states (the TrackAudioFeed, by trackId) run parallel.
        std::vector<gc::core::project::AudioRegion> regionRecords;
        std::vector<std::array<float, 64>> regionPeaks;
        std::vector<std::int64_t> regionSourceTotals;   // the source's project-rate length per region (the card's trim bound)
        std::vector<int> regionStreamStates;   // engine::StreamState per region
        std::vector<int> trackStreamStates;    // per lane (trackIds order)
    std::vector<std::int32_t> trackUnderruns;   // 2026-12-10: the counted starvation spans per lane (D12 honesty)
        std::int64_t barFrames = 0;            // Transport::barLengthSamples at the current rate/tempo
        std::int64_t selectedRegionId = 0;     // UI-transient (AD-24)
        gc::String hint;                     // the shell's refusal/hint line (empty = none)

        // Story 16: the Export card's shell-owned state — the busy/progress/
        // result line (the choice and the card's open state are the pane's
        // UI-transient state).
        struct ExportState
        {
            bool busy = false;
            bool done = false;                 // a finished export's result stands
            std::int64_t framesDone = 0;
            std::int64_t framesTotal = 0;
            int filesWritten = 0;
            gc::String message;              // result/refusal text (empty while busy)

            bool operator== (const ExportState&) const = default;
        };
        ExportState exportState;
    };

    //==========================================================================
    // The REGION CARD (D7): the selected region's precise editor — name, the
    // lengthBars steppers, the trim in/out handles on the source's waveform
    // strip, the fade in/out handles on the region's edge strip, the loop
    // toggle and remove. Each gesture is ONE command (the pane forwards to
    // its shell listener); an unchanged gesture commits nothing.
    //==========================================================================
    class RegionCard final : public juce::Component
    {
    public:
        struct Feed
        {
            gc::core::project::AudioRegion region {};
            std::array<float, 64> peaks {};       // the shells' bounded cache
            std::int64_t sourceFramesTotal = 0;   // the source's project-rate length (the trim domain's bound)
            std::int64_t regionFramesTotal = 0;   // lengthBars × the bar grid (the fade domain's bound)

            bool operator== (const Feed& other) const
            {
                return region == other.region && sourceFramesTotal == other.sourceFramesTotal
                           && regionFramesTotal == other.regionFramesTotal && peaks == other.peaks;
            }
        };

        class CardListener
        {
        public:
            virtual ~CardListener() = default;
            virtual void arrangeRegionEdit (const gc::core::project::AudioRegion& before,
                                            const gc::core::project::AudioRegion& after) = 0;
            virtual void arrangeRegionRemove (const gc::core::project::AudioRegion& region) = 0;
        };

        explicit RegionCard (CardListener& listenerIn)
            : listener (listenerIn)
        {
            setOpaque (false);
            setWantsKeyboardFocus (false);
            addAndMakeVisible (nameField);
            nameField.setFont (juce::Font (juce::FontOptions (13.0f)));
            nameField.onReturnKey = [this] { commitName(); };
            nameField.onFocusLost = [this] { commitName(); };
        }

        void setFeed (const Feed& newFeed)
        {
            if (newFeed == cardFeed)
                return;
            cardFeed = newFeed;
            if (fromToolkitText (nameField.getText()) != cardFeed.region.name)
                nameField.setText (toolkitText (cardFeed.region.name), juce::dontSendNotification);
            repaint();
        }

        [[nodiscard]] const Feed& feed() const noexcept { return cardFeed; }

        //======================================================================
        // Geometry (the tests drive the gestures by position; ≥ 44 dp rows).
        //======================================================================
        [[nodiscard]] juce::Rectangle<int> nameRow() const { return getLocalBounds().removeFromTop (rowH()).reduced (8, 0); }
        // Story 17 (DG1): the START row — a bar-precise stepper, so a 1-bar
        // region at bar 200 is movable by touch even though the 256-bar
        // overview renders it 1 px wide.
        [[nodiscard]] juce::Rectangle<int> startRow() const { return getLocalBounds().withTrimmedTop (rowH()).removeFromTop (rowH()).reduced (8, 0); }
        [[nodiscard]] juce::Rectangle<int> startMinus() const { return startRow().removeFromLeft (48); }
        [[nodiscard]] juce::Rectangle<int> startPlus() const { return startRow().removeFromRight (48); }
        [[nodiscard]] juce::Rectangle<int> lengthRow() const { return getLocalBounds().withTrimmedTop (2 * rowH()).removeFromTop (rowH()).reduced (8, 0); }
        [[nodiscard]] juce::Rectangle<int> lengthMinus() const { return lengthRow().removeFromLeft (48); }
        [[nodiscard]] juce::Rectangle<int> lengthPlus() const { return lengthRow().removeFromRight (48); }
        [[nodiscard]] juce::Rectangle<int> waveStrip() const
        {
            return getLocalBounds().withTrimmedTop (3 * rowH()).removeFromTop (waveH()).reduced (8, 6);
        }
        // The fade strip: the REGION's outer edges (D8) — its own row, the
        // fade handles live at their linear positions inside it.
        [[nodiscard]] juce::Rectangle<int> fadeStrip() const
        {
            return getLocalBounds().withTrimmedTop (3 * rowH() + waveH()).removeFromTop (48).reduced (8, 6);
        }
        // 2026-12-10 (hands-check W88): every mapping below multiplies the 0..1
        // RATIO by the strip width and casts the PRODUCT to int. The original
        // form cast the ratio first (`(int) ratio * width`), so every grip
        // snapped to an edge: a 68 % trim-out drew at the strip's left edge and
        // vanished under the trim-in grip.
        [[nodiscard]] static int ratioToX (const juce::Rectangle<int>& strip, double ratio)
        {
            return visibleHandleX (strip, strip.getX()
                                              + (int) (gc::clamp (0.0, 1.0, ratio) * (double) strip.getWidth()));
        }
        [[nodiscard]] int trimInX() const
        {
            const auto strip = waveStrip();
            const std::int64_t total = std::max<std::int64_t> (1, cardFeed.sourceFramesTotal);
            return ratioToX (strip, (double) cardFeed.region.sourceOffsetFrames / (double) total);
        }
        [[nodiscard]] int trimOutX() const
        {
            const auto strip = waveStrip();
            const std::int64_t total = std::max<std::int64_t> (1, cardFeed.sourceFramesTotal);
            const std::int64_t out = cardFeed.region.sourceOffsetFrames + cardFeed.region.sourceLengthFrames;
            return ratioToX (strip, (double) out / (double) total);
        }
        // 2026-12-10 (hands-check W88): a handle at 100 % mapped to strip.getRight(),
        // which is ONE PAST the last pixel - the 2 px grip was clipped away and the
        // owner could not see the trim-out (or a zero fade-out) grip at all. Keep
        // every drawn grip inside the strip.
        [[nodiscard]] static int visibleHandleX (const juce::Rectangle<int>& strip, int x)
        {
            return gc::clamp (strip.getX(), strip.getX() + gc::maxOf (1, strip.getWidth()) - 1, x);
        }
        // The drag preview's x for a source-domain / region-domain frame (the
        // same mapping trimInX/fadeInX use, clamped inside the strip).
        [[nodiscard]] int xForSourceFrame (std::int64_t frame) const
        {
            const auto total = std::max<std::int64_t> (1, cardFeed.sourceFramesTotal);
            return ratioToX (waveStrip(), (double) gc::clamp<std::int64_t> (0, total, frame) / (double) total);
        }
        [[nodiscard]] int xForRegionFrame (std::int64_t frame) const
        {
            const auto total = std::max<std::int64_t> (1, cardFeed.regionFramesTotal);
            return ratioToX (fadeStrip(), (double) gc::clamp<std::int64_t> (0, total, frame) / (double) total);
        }
        [[nodiscard]] int fadeInX() const
        {
            const auto total = std::max<std::int64_t> (1, cardFeed.regionFramesTotal);
            return ratioToX (fadeStrip(), (double) gc::minOf (cardFeed.region.fadeInFrames, total) / (double) total);
        }
        [[nodiscard]] int fadeOutX() const
        {
            const auto strip = fadeStrip();
            const auto total = std::max<std::int64_t> (1, cardFeed.regionFramesTotal);
            // Counted from the right edge, so the ratio is mirrored.
            const double ratio = (double) gc::minOf (cardFeed.region.fadeOutFrames, total) / (double) total;
            return visibleHandleX (strip, strip.getRight()
                                              - (int) (gc::clamp (0.0, 1.0, ratio) * (double) strip.getWidth()));
        }
        [[nodiscard]] juce::Rectangle<int> trimHandleCell (int x) const
        {
            return { x - 22, waveStrip().getY(), 44, waveStrip().getHeight() };
        }
        [[nodiscard]] juce::Rectangle<int> fadeHandleCell (int x) const
        {
            return { x - 22, fadeStrip().getY(), 44, fadeStrip().getHeight() };
        }
        [[nodiscard]] juce::Rectangle<int> bottomRow() const
        {
            // The loop/remove row: the 44 dp cell height (the reduced insets
            // keep the cells at exactly the card row's height).
            return getLocalBounds().removeFromBottom (rowH()).reduced (8, 0);
        }
        [[nodiscard]] juce::Rectangle<int> loopCell() const { return bottomRow().removeFromLeft (110).reduced (2, 2); }
        [[nodiscard]] juce::Rectangle<int> removeCell() const { return bottomRow().removeFromRight (110).reduced (2, 2); }
        // Story 17: the card's CLOSE affordance (UI-transient; the pane owns
        // the selection, so the card asks it to clear).
        [[nodiscard]] juce::Rectangle<int> closeCell() const
        {
            auto row = bottomRow();
            return row.withSizeKeepingCentre (110, row.getHeight()).reduced (2, 2);
        }
        std::function<void()> onClose;

        //======================================================================
        // juce::Component
        //======================================================================
        void paint (juce::Graphics& g) override
        {
            using Pad = PadUiColours;
            g.fillAll (juce::Colour (Pad::paneBackground));
            g.setColour (juce::Colour (Pad::detailText));
            g.drawRect (getLocalBounds(), 1);

            // Name row (the touch-typable TextEditor hosts the rename).
            g.setColour (juce::Colour (Pad::text));
            g.setFont (12.0f);
            g.drawText (toolkitText ("REGION"), nameRow().removeFromLeft (60), juce::Justification::centredLeft);

            // Start row (whole bars — the −/+ steppers; story 17's bar-precise
            // control for a 1 px-wide overview region).
            g.drawText (toolkitText ("START (BAR)"), startRow().removeFromLeft (110), juce::Justification::centredLeft);
            g.setFont (juce::Font (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(), 12.0f, juce::Font::plain)));
            g.drawText (toolkitText (gc::String (cardFeed.region.startBar)), startRow(), juce::Justification::centred);
            g.setFont (12.0f);

            // Length row (whole bars, D2 — the −/+ steppers, ONE command per tap).
            g.drawText (toolkitText ("LENGTH (BARS)"), lengthRow().removeFromLeft (110), juce::Justification::centredLeft);
            g.setFont (juce::Font (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(), 12.0f, juce::Font::plain)));
            g.drawText (toolkitText (gc::String (cardFeed.region.lengthBars)), lengthRow(), juce::Justification::centred);
            g.drawText (toolkitText (gc::String ((std::int64_t) cardFeed.regionFramesTotal) + " f"),
                        lengthRow(), juce::Justification::centredRight);

            // 2026-12-10 (hands-check W91): the START/LENGTH steppers are DRAWN.
            // They were live 48 px hit targets with no paint at all, so a touch
            // user could not see - let alone discover - the length control.
            for (const auto& cell : { startMinus(), startPlus(), lengthMinus(), lengthPlus() })
            {
                g.setColour (juce::Colour (Pad::buttonIdle));
                g.fillRect (cell.reduced (2, 6));
            }
            g.setColour (juce::Colour (Pad::text));
            g.setFont (14.0f);
            g.drawText (toolkitText ("-"), startMinus(), juce::Justification::centred);
            g.drawText (toolkitText ("+"), startPlus(), juce::Justification::centred);
            g.drawText (toolkitText ("-"), lengthMinus(), juce::Justification::centred);
            g.drawText (toolkitText ("+"), lengthPlus(), juce::Justification::centred);
            g.setFont (12.0f);

            // The waveform strip (the peaks cache; no decode here, D7), the
            // trim bounds (amber grips).
            auto strip = waveStrip();
            g.setColour (juce::Colour (Pad::rowStripe));
            g.fillRect (strip);
            g.setColour (juce::Colour (Pad::tierActive));
            for (int bucket = 0; bucket < 64; ++bucket)
            {
                const int x = strip.getX() + (strip.getWidth() * bucket) / 64;
                const int w = gc::maxOf (1, strip.getWidth() / 64);
                const float peak = cardFeed.peaks[(std::size_t) bucket];
                if (peak <= 0.0f)
                    continue;
                const int h = (int) ((double) (strip.getHeight() / 2 - 2) * (double) gc::clamp (0.0f, 1.0f, peak));
                const int midY = strip.getCentreY();
                g.fillRect (x, midY - h, w, h * 2);
            }
            // 2026-12-10 (hands-check W88): the grips draw in the bright text
            // token - amber on an amber waveform was invisible once a grip left
            // the strip's edge - and they FOLLOW the pointer while dragging
            // (mouseDrag tracked dragFrame but the paint ignored it, so a drag
            // gave no feedback at all until release).
            const int trimInDraw = dragging == Drag::trimIn ? xForSourceFrame (dragFrame) : trimInX();            const int trimOutDraw = dragging == Drag::trimOut ? xForSourceFrame (dragFrame) : trimOutX();
            g.setColour (juce::Colour (Pad::rowStripe).contrasting (0.9f));
            g.fillRect (trimInDraw - 1, strip.getY(), 3, strip.getHeight());
            g.fillRect (trimOutDraw - 1, strip.getY(), 3, strip.getHeight());
            g.setFont (10.0f);
            g.drawText (toolkitText ("TRIM IN/OUT"), strip.removeFromBottom (14), juce::Justification::centredLeft);

            // The fade strip (the region's outer edges; the linear fades).
            auto fade = fadeStrip();
            g.setColour (juce::Colour (Pad::rowStripe));
            g.fillRect (fade);
            const int fadeInDraw = dragging == Drag::fadeIn ? xForRegionFrame (dragFrame) : fadeInX();
            const int fadeOutDraw = dragging == Drag::fadeOut ? xForRegionFrame (dragFrame) : fadeOutX();
            g.setColour (juce::Colour (Pad::tierActive).withAlpha (0.35f));
            if (fadeOutDraw > fadeInDraw)
                g.fillRect (fadeInDraw, fade.getY(), fadeOutDraw - fadeInDraw, fade.getHeight());
            g.setColour (juce::Colour (Pad::rowStripe).contrasting (0.9f));
            g.fillRect (fadeInDraw - 1, fade.getY(), 3, fade.getHeight());
            g.fillRect (fadeOutDraw - 1, fade.getY(), 3, fade.getHeight());
            g.setFont (10.0f);
            g.setColour (juce::Colour (Pad::detailText));
            g.drawText (toolkitText ("FADE IN/OUT"), fade.removeFromBottom (14), juce::Justification::centredLeft);

            // Loop + remove.
            g.setColour (juce::Colour (cardFeed.region.loop != 0 ? Pad::buttonActive : Pad::buttonIdle));
            g.fillRect (loopCell());
            g.setColour (juce::Colour (Pad::text));
            g.setFont (12.0f);
            g.drawText (toolkitText (cardFeed.region.loop != 0 ? "LOOP ON" : "LOOP OFF"), loopCell(), juce::Justification::centred);
            g.setColour (juce::Colour (Pad::dangerRefusal));
            g.drawText (toolkitText ("REMOVE"), removeCell(), juce::Justification::centred);
            g.setColour (juce::Colour (Pad::text));
            g.drawText (toolkitText ("CLOSE"), closeCell(), juce::Justification::centred);
        }

        void resized() override
        {
            nameField.setBounds (nameRow().withTrimmedLeft (64).reduced (2, 2));
        }

        void mouseDown (const juce::MouseEvent& event) override
        {
            const auto position = event.position.toInt();
            // The handles: the nearest grip inside its ≥ 44 dp cell wins.
            Drag candidate = Drag::none;
            int best = 24;
            const Drag trims[2] = { Drag::trimIn, Drag::trimOut };
            const int trimXs[2] = { trimInX(), trimOutX() };
            for (int i = 0; i < 2; ++i)
                if (trimHandleCell (trimXs[i]).contains (position))
                {
                    const int distance = std::abs (position.x - trimXs[i]);
                    if (distance < best)
                    {
                        best = distance;
                        candidate = trims[i];
                    }
                }
            const Drag fades[2] = { Drag::fadeIn, Drag::fadeOut };
            const int fadeXs[2] = { fadeInX(), fadeOutX() };
            for (int i = 0; i < 2; ++i)
                if (fadeHandleCell (fadeXs[i]).contains (position))
                {
                    const int distance = std::abs (position.x - fadeXs[i]);
                    if (distance < best)
                    {
                        best = distance;
                        candidate = fades[i];
                    }
                }
            if (candidate != Drag::none)
            {
                dragging = candidate;
                dragBefore = cardFeed.region;
                dragStartX_ = position.x;   // 2026-12-10: the tap-vs-drag slop's origin
                // 2026-12-10: the drag tracks SCREEN x. JUCE may deliver drag
                // events relative to whichever component sits under the pointer,
                // so component-relative positions were unreliable (hands-check
                // W88: the preview jumped to the strip's left edge).
                dragStartScreenX_ = event.getScreenPosition().x;
                dragFrame = candidate == Drag::trimIn ? cardFeed.region.sourceOffsetFrames
                           : candidate == Drag::trimOut ? cardFeed.region.sourceOffsetFrames
                                                              + cardFeed.region.sourceLengthFrames
                           : candidate == Drag::fadeIn ? cardFeed.region.fadeInFrames
                                                       : cardFeed.region.fadeOutFrames;
                return;
            }
            if (startMinus().contains (position))
                commitStart (cardFeed.region.startBar - 1);
            else if (startPlus().contains (position))
                commitStart (cardFeed.region.startBar + 1);
            else if (lengthMinus().contains (position))
                commitLength (cardFeed.region.lengthBars - 1);
            else if (lengthPlus().contains (position))
                commitLength (cardFeed.region.lengthBars + 1);
            else if (loopCell().contains (position))
                commitLoop (cardFeed.region.loop == 0 ? 1 : 0);
            else if (removeCell().contains (position))
                listener.arrangeRegionRemove (cardFeed.region);
            else if (closeCell().contains (position))
            {
                if (onClose != nullptr)
                    onClose();
            }
        }

        void mouseDrag (const juce::MouseEvent& event) override
        {
            if (dragging == Drag::none)
                return;
            dragFrame = frameAtX (dragX (event));
            repaint();
        }

        void mouseUp (const juce::MouseEvent& event) override
        {
            if (dragging == Drag::none)
                return;
            // 2026-12-10 (hands-check W88): a TAP on a grip (no movement)
            // commits nothing. The release maps the pointer's x to frames, so
            // without this a click a few pixels inside a grip trimmed or faded
            // by exactly that distance.
            if (std::abs (dragX (event) - dragStartX_) < 3)
            {
                dragging = Drag::none;
                return;
            }
            const std::int64_t frame = frameAtX (dragX (event));
            const auto before = dragBefore;
            auto after = cardFeed.region;
            const Drag kind = dragging;
            dragging = Drag::none;
            switch (kind)
            {
                case Drag::trimIn:
                    after.sourceOffsetFrames =
                        gc::clamp (std::int64_t { 0 },
                                      after.sourceOffsetFrames + after.sourceLengthFrames - 1, frame);
                    // The in-handle drags the trim start: the length shrinks with
                    // it, so offset + length never passes the card's source total.
                    after.sourceLengthFrames =
                        gc::clamp (std::int64_t { 1 },
                                      std::max<std::int64_t> (1, cardFeed.sourceFramesTotal - after.sourceOffsetFrames),
                                      after.sourceLengthFrames);
                    break;
                case Drag::trimOut:
                    after.sourceLengthFrames =
                        gc::clamp (std::int64_t { 1 },
                                      std::max<std::int64_t> (1, cardFeed.sourceFramesTotal - after.sourceOffsetFrames),
                                      frame - after.sourceOffsetFrames);
                    break;
                case Drag::fadeIn:
                    after.fadeInFrames =
                        gc::clamp (std::int64_t { 0 }, gc::core::kMaxRegionFadeFrames, frame);
                    break;
                case Drag::fadeOut:
                    after.fadeOutFrames =
                        gc::clamp (std::int64_t { 0 }, gc::core::kMaxRegionFadeFrames,
                                      cardFeed.regionFramesTotal - frame);
                    break;
                default: break;
            }
            listener.arrangeRegionEdit (before, after);
            repaint();
        }

    private:
        enum class Drag { none, trimIn, trimOut, fadeIn, fadeOut };

        [[nodiscard]] static int rowH() { return Geometry::cardRowH; }
        [[nodiscard]] static int waveH() { return Geometry::cardWaveH; }

        [[nodiscard]] std::int64_t frameAtX (int x) const
        {
            // The trim strip maps to the SOURCE domain; the fade strip to the
            // REGION domain (the handle being dragged decides).
            const auto strip = dragging == Drag::fadeIn || dragging == Drag::fadeOut ? fadeStrip() : waveStrip();
            const std::int64_t total = (dragging == Drag::fadeIn || dragging == Drag::fadeOut)
                                           ? std::max<std::int64_t> (1, cardFeed.regionFramesTotal)
                                           : std::max<std::int64_t> (1, cardFeed.sourceFramesTotal);
            return gc::clamp (std::int64_t { 0 }, total,
                                 (std::int64_t) ((double) (x - strip.getX())
                                                 / (double) std::max (1, strip.getWidth()) * (double) total));
        }

        void commitStart (int startBar)
        {
            auto after = cardFeed.region;
            after.startBar = gc::clamp (0, gc::core::kMaxArrangementBars - after.lengthBars, startBar);
            if (after.startBar == cardFeed.region.startBar)
                return;
            listener.arrangeRegionEdit (cardFeed.region, after);
            repaint();
        }
        void commitLength (int lengthBars)
        {
            auto after = cardFeed.region;
            after.lengthBars = gc::clamp (gc::core::kMinRegionLengthBars,
                                             gc::core::kMaxArrangementBars - after.startBar, lengthBars);
            listener.arrangeRegionEdit (cardFeed.region, after);
            repaint();
        }
        void commitLoop (int loop)
        {
            auto after = cardFeed.region;
            after.loop = loop;
            listener.arrangeRegionEdit (cardFeed.region, after);
            repaint();
        }
        void commitName()
        {
            auto after = cardFeed.region;
            after.name = fromToolkitText (nameField.getText());
            listener.arrangeRegionEdit (cardFeed.region, after);
        }

        CardListener& listener;
        Feed cardFeed {};
        juce::TextEditor nameField;
        Drag dragging = Drag::none;
        gc::core::project::AudioRegion dragBefore {};
        std::int64_t dragFrame = 0;
        int dragStartX_ = 0;   // 2026-12-10: the grip tap-vs-drag slop origin (component x)
        int dragStartScreenX_ = 0;   // 2026-12-10: the drag's origin in SCREEN coordinates
        [[nodiscard]] int dragX (const juce::MouseEvent& event) const
        {
            return dragStartX_ + (int) (event.getScreenPosition().x - (float) dragStartScreenX_);
        }

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (RegionCard)
    };

    //==========================================================================
    // Story 17 (DG1): the SPAN CARD — the bar-precise editor for a selected
    // clip span. A 1-bar span is 1 px wide on the 256-bar overview, so the
    // remove/resize/move gestures are unreachable by touch there; this card
    // gives START and LENGTH |1-bar steppers (each a ≥ 44 dp cell) that issue
    // the SAME ONE SetSpanCommand per gesture. The pane owns the selection
    // (UI-transient) and shows/hides the card.
    //==========================================================================
    class SpanCard final : public juce::Component
    {
    public:
        struct Feed
        {
            gc::core::project::ArrangementSpan span {};
            gc::String clipName;

            bool operator== (const Feed& other) const
            {
                return span == other.span && clipName == other.clipName;
            }
        };

        explicit SpanCard (Listener& listenerIn) : listener (listenerIn)
        {
            setOpaque (false);
            setWantsKeyboardFocus (false);
        }

        void setFeed (const Feed& newFeed)
        {
            if (newFeed == cardFeed)
                return;
            cardFeed = newFeed;
            repaint();
        }
        [[nodiscard]] const Feed& feed() const noexcept { return cardFeed; }

        static constexpr int rowH = 48;

        [[nodiscard]] juce::Rectangle<int> row (int index) const
        {
            return getLocalBounds().withTrimmedTop (index * rowH).removeFromTop (rowH).reduced (8, 0);
        }
        [[nodiscard]] juce::Rectangle<int> removeCell() const { return row (0).removeFromLeft (110).reduced (2, 2); }
        [[nodiscard]] juce::Rectangle<int> closeCell() const { return row (0).removeFromRight (110).reduced (2, 2); }
        [[nodiscard]] juce::Rectangle<int> startMinus() const { return row (1).removeFromLeft (48).reduced (2, 2); }
        [[nodiscard]] juce::Rectangle<int> startPlus() const { return row (1).removeFromRight (48).reduced (2, 2); }
        [[nodiscard]] juce::Rectangle<int> lengthMinus() const { return row (2).removeFromLeft (48).reduced (2, 2); }
        [[nodiscard]] juce::Rectangle<int> lengthPlus() const { return row (2).removeFromRight (48).reduced (2, 2); }

        void paint (juce::Graphics& g) override
        {
            using Pad = PadUiColours;
            g.fillAll (juce::Colour (Pad::paneBackground));
            g.setColour (juce::Colour (Pad::detailText));
            g.drawRect (getLocalBounds(), 1);
            g.setFont (12.0f);
            g.setColour (juce::Colour (Pad::text));
            g.drawText (toolkitText ("SPAN " + cardFeed.clipName), row (0).withTrimmedLeft (118).withTrimmedRight (118),
                        juce::Justification::centredLeft, true);
            g.setColour (juce::Colour (Pad::dangerRefusal));
            g.drawText (toolkitText ("REMOVE"), removeCell(), juce::Justification::centred);
            g.setColour (juce::Colour (Pad::text));
            g.drawText (toolkitText ("CLOSE"), closeCell(), juce::Justification::centred);

            g.drawText (toolkitText ("START (BAR)"), row (1).removeFromLeft (110), juce::Justification::centredLeft);
            g.setFont (juce::Font (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(), 13.0f, juce::Font::plain)));
            g.drawText (toolkitText (gc::String (cardFeed.span.startBar)), row (1), juce::Justification::centred);
            g.setFont (12.0f);
            g.drawText (toolkitText ("LENGTH (BARS)"), row (2).removeFromLeft (110), juce::Justification::centredLeft);
            g.setFont (juce::Font (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(), 13.0f, juce::Font::plain)));
            g.drawText (toolkitText (gc::String (cardFeed.span.endBar - cardFeed.span.startBar)), row (2),
                        juce::Justification::centred);
        }

        void mouseDown (const juce::MouseEvent& event) override
        {
            const auto position = event.position.toInt();
            if (startMinus().contains (position))
                commitStart (cardFeed.span.startBar - 1);
            else if (startPlus().contains (position))
                commitStart (cardFeed.span.startBar + 1);
            else if (lengthMinus().contains (position))
                commitLength (lengthBars() - 1);
            else if (lengthPlus().contains (position))
                commitLength (lengthBars() + 1);
            else if (removeCell().contains (position))
                listener.arrangeSpanRemove (cardFeed.span);
            else if (closeCell().contains (position))
            {
                if (onClose != nullptr)
                    onClose();
            }
        }

        std::function<void()> onClose;

    private:
        [[nodiscard]] int lengthBars() const { return gc::maxOf (1, cardFeed.span.endBar - cardFeed.span.startBar); }

        void commitStart (int startBar)
        {
            const int length = lengthBars();
            const int s = gc::clamp (0, gc::core::kMaxArrangementBars - length, startBar);
            if (s == cardFeed.span.startBar)
                return;
            listener.arrangeSpanMove (cardFeed.span, s, s + length);
        }
        void commitLength (int newLength)
        {
            const int length = gc::clamp (1, gc::core::kMaxArrangementBars - cardFeed.span.startBar, newLength);
            if (length == lengthBars())
                return;
            listener.arrangeSpanResize (cardFeed.span, cardFeed.span.startBar + length);
        }

        Listener& listener;
        Feed cardFeed {};
    };

    //==========================================================================
    // Story 16 (CAP-13/AD-16): the EXPORT CARD (ui-framework |1 — export is a
    // card inside Arrange, never a tab). Mix or stems, 16/24-bit, 44.1/48 kHz,
    // EXPORT, and the shell's busy/progress/result line. Every cell clears the
    // 44 dp floor; the card overlays the lane area and never scrolls
    // horizontally. The pane owns the choice + the open state (UI-transient);
    // the shell owns the render and the feed.
    //==========================================================================
    class ExportCard final : public juce::Component
    {
    public:
        struct State
        {
            bool stems = false;
            int bitDepth = gc::core::kExportBitDepth24;
            int sampleRateHz = gc::core::kExportRate48000;
            bool busy = false;
            bool done = false;
            std::int64_t framesDone = 0;
            std::int64_t framesTotal = 0;
            int filesWritten = 0;
            gc::String message;

            bool operator== (const State&) const = default;
        };

        class CardListener
        {
        public:
            virtual ~CardListener() = default;
            virtual void exportChoiceChanged (bool stems, int bitDepth, int sampleRateHz) = 0;
            virtual void exportStartRequested() = 0;
            virtual void exportCancelRequested() = 0;
            virtual void exportCloseRequested() = 0;
        };

        explicit ExportCard (CardListener& listenerIn) : listener (listenerIn)
        {
            setOpaque (false);
            setWantsKeyboardFocus (false);
        }

        void setState (const State& newState)
        {
            if (newState == state)
                return;
            state = newState;
            repaint();
        }

        [[nodiscard]] const State& feed() const noexcept { return state; }

        //======================================================================
        // Geometry (the tests drive the gestures by position; ≥ 44 dp rows).
        //======================================================================
        static constexpr int rowH = 48;
        static constexpr int cellW = 120;

        [[nodiscard]] juce::Rectangle<int> row (int index) const
        {
            return getLocalBounds().withTrimmedTop (index * rowH).removeFromTop (rowH).reduced (8, 0);
        }
        [[nodiscard]] juce::Rectangle<int> cell (int rowIndex, int column) const
        {
            auto r = row (rowIndex).withTrimmedLeft (100);
            r.removeFromLeft (column * (cellW + 6));
            return r.removeFromLeft (cellW).reduced (2, 2);
        }
        [[nodiscard]] juce::Rectangle<int> formatRow() const { return row (0); }
        [[nodiscard]] juce::Rectangle<int> mixCell() const { return cell (0, 0); }
        [[nodiscard]] juce::Rectangle<int> stemsCell() const { return cell (0, 1); }
        [[nodiscard]] juce::Rectangle<int> depthRow() const { return row (1); }
        [[nodiscard]] juce::Rectangle<int> depth16Cell() const { return cell (1, 0); }
        [[nodiscard]] juce::Rectangle<int> depth24Cell() const { return cell (1, 1); }
        [[nodiscard]] juce::Rectangle<int> rateRow() const { return row (2); }
        [[nodiscard]] juce::Rectangle<int> rate44Cell() const { return cell (2, 0); }
        [[nodiscard]] juce::Rectangle<int> rate48Cell() const { return cell (2, 1); }
        [[nodiscard]] juce::Rectangle<int> actionRow() const { return row (3); }
        [[nodiscard]] juce::Rectangle<int> exportCell() const
        {
            return actionRow().withTrimmedLeft (100).removeFromLeft (150).reduced (2, 2);
        }
        [[nodiscard]] juce::Rectangle<int> cancelCell() const { return exportCell(); }
        [[nodiscard]] juce::Rectangle<int> closeCell() const
        {
            return actionRow().removeFromRight (110).reduced (2, 2);
        }
        [[nodiscard]] juce::Rectangle<int> messageRow() const { return row (4); }

        //======================================================================
        void paint (juce::Graphics& g) override
        {
            using Pad = PadUiColours;
            g.fillAll (juce::Colour (Pad::paneBackground));
            g.setColour (juce::Colour (Pad::detailText));
            g.drawRect (getLocalBounds(), 1);

            const auto chip = [&] (juce::Rectangle<int> rect, const gc::String& text, bool active,
                                   std::uint32_t activeColour)
            {
                g.setColour (juce::Colour (active ? activeColour : Pad::buttonIdle));
                g.fillRect (rect);
                g.setColour (juce::Colour (Pad::text));
                g.setFont (juce::Font (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(), 12.0f,
                                                          juce::Font::plain)));
                g.drawText (toolkitText (text), rect, juce::Justification::centred);
            };
            const auto label = [&] (juce::Rectangle<int> rect, const gc::String& text)
            {
                g.setColour (juce::Colour (Pad::detailText));
                g.setFont (12.0f);
                g.drawText (toolkitText (text), rect, juce::Justification::centredLeft);
            };

            label (formatRow(), "FORMAT");
            chip (mixCell(), "MIX", ! state.stems, Pad::tierActive);
            chip (stemsCell(), "STEMS", state.stems, Pad::tierActive);
            label (depthRow(), "BIT DEPTH");
            chip (depth16Cell(), "16-BIT", state.bitDepth == gc::core::kExportBitDepth16, Pad::tierActive);
            chip (depth24Cell(), "24-BIT", state.bitDepth == gc::core::kExportBitDepth24, Pad::tierActive);
            label (rateRow(), "SAMPLE RATE");
            chip (rate44Cell(), "44.1 kHz", state.sampleRateHz == gc::core::kExportRate44100, Pad::tierActive);
            chip (rate48Cell(), "48 kHz", state.sampleRateHz == gc::core::kExportRate48000, Pad::tierActive);

            if (state.busy)
                chip (cancelCell(), "CANCEL", false, Pad::tierActive);
            else
                chip (exportCell(), "EXPORT", true, Pad::tierActive);
            if (! state.busy)
            {
                g.setColour (juce::Colour (Pad::buttonIdle));
                g.fillRect (closeCell());
                g.setColour (juce::Colour (Pad::text));
                g.setFont (12.0f);
                g.drawText (toolkitText ("CLOSE"), closeCell(), juce::Justification::centred);
            }

            // The status line: the live progress while busy, the result or
            // refusal when done, the one-line explanation otherwise (mono
            // numbers, |3).
            auto message = messageRow();
            g.setFont (juce::Font (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(), 11.0f,
                                                      juce::Font::plain)));
            g.setColour (juce::Colour (state.busy ? Pad::rtTeal
                                                  : state.done ? Pad::tierActive : Pad::detailText));
            gc::String text = state.message;
            if (state.busy)
            {
                const int percent = state.framesTotal > 0
                                        ? (int) ((state.framesDone * 100) / state.framesTotal)
                                        : 0;
                text = "RENDERING " + gc::String (percent) + " % | "
                       + gc::String ((std::int64_t) state.framesDone) + " / "
                       + gc::String ((std::int64_t) state.framesTotal) + " frames";
            }
            else if (state.done && text.isEmpty())
                text = "wrote " + gc::String (state.filesWritten) + " file(s) | "
                       + gc::String ((std::int64_t) state.framesTotal) + " frames";
            else if (text.isEmpty())
                text = "bar 0 to the arrangement's end + tail | mix or stems | "
                       + gc::String (state.bitDepth) + "-bit | " + gc::String (state.sampleRateHz) + " Hz";
            g.drawText (toolkitText (text), message, juce::Justification::centredLeft, true);
        }

        void mouseDown (const juce::MouseEvent& event) override
        {
            const auto position = event.position.toInt();
            if (state.busy)
            {
                if (cancelCell().contains (position))
                    listener.exportCancelRequested();
                return;
            }
            if (mixCell().contains (position))
                listener.exportChoiceChanged (false, state.bitDepth, state.sampleRateHz);
            else if (stemsCell().contains (position))
                listener.exportChoiceChanged (true, state.bitDepth, state.sampleRateHz);
            else if (depth16Cell().contains (position))
                listener.exportChoiceChanged (state.stems, gc::core::kExportBitDepth16, state.sampleRateHz);
            else if (depth24Cell().contains (position))
                listener.exportChoiceChanged (state.stems, gc::core::kExportBitDepth24, state.sampleRateHz);
            else if (rate44Cell().contains (position))
                listener.exportChoiceChanged (state.stems, state.bitDepth, gc::core::kExportRate44100);
            else if (rate48Cell().contains (position))
                listener.exportChoiceChanged (state.stems, state.bitDepth, gc::core::kExportRate48000);
            else if (exportCell().contains (position))
                listener.exportStartRequested();
            else if (closeCell().contains (position))
                listener.exportCloseRequested();
        }

    private:
        CardListener& listener;
        State state {};

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ExportCard)
    };

    explicit ArrangeTimeline (Listener& listenerIn)
        : listener (listenerIn)
        , cardForward (listenerIn)
        , regionCard (cardForward)
        , spanCard (listenerIn)
        , exportForward (*this)
        , exportCardPanel (exportForward)
    {
        setOpaque (true);
        setWantsKeyboardFocus (false);
        addAndMakeVisible (regionCard);
        regionCard.setVisible (false);
        regionCard.onClose = [this] { listener.arrangeRegionSelected (0); };
        addChildComponent (spanCard);
        spanCard.setVisible (false);
        spanCard.onClose = [this]
        {
            clearSpanSelection();
            repaint();
        };
        addChildComponent (exportCardPanel);
        exportCardPanel.setVisible (false);
        refreshExportCard();
    }

    void setFeed (const Feed& newFeed)
    {
        const bool changed = ! (newFeed.arrange == feed.arrange)
                             || newFeed.trackIds != feed.trackIds || newFeed.trackNames != feed.trackNames
                             || newFeed.clipIds != feed.clipIds || newFeed.clipNames != feed.clipNames
                             || newFeed.clipLengths != feed.clipLengths || newFeed.clipTracks != feed.clipTracks
                             || newFeed.selectedClipId != feed.selectedClipId
                             || newFeed.captureArmed != feed.captureArmed
                             || newFeed.captureActive != feed.captureActive
                             || newFeed.regionRecords != feed.regionRecords
                             || newFeed.regionSourceTotals != feed.regionSourceTotals
                             || newFeed.regionStreamStates != feed.regionStreamStates
                             || newFeed.trackStreamStates != feed.trackStreamStates
                             || newFeed.trackUnderruns != feed.trackUnderruns
                             || newFeed.selectedRegionId != feed.selectedRegionId
                             || newFeed.barFrames != feed.barFrames
                             || newFeed.exportState != feed.exportState
                             || newFeed.hint != feed.hint;
        if (! changed)
        {
            // The peaks ride their own change check (the shells' cache updates
            // on a doc revision; the array compare is cheap at ≤ 64 regions) —
            // and the open card's Feed rebuilds with them.
            if (newFeed.regionPeaks != feed.regionPeaks)
            {
                feed.regionPeaks = newFeed.regionPeaks;
                refreshRegionCard();
                refreshSpanCard();
                repaint();
            }
            return;
        }
        const bool regionSelectionChanged = newFeed.selectedRegionId != feed.selectedRegionId;
        feed = newFeed;
        // The cards follow their doc mirrors while open (the command record
        // moves them; an unchanged feed repaints nothing).
        refreshRegionCard();
        refreshSpanCard();
        refreshExportCard();
        resized();
        // Story 24: opening a region card brings its track into the lane
        // viewport (the viewport now ends above the card).
        if (regionSelectionChanged && feed.selectedRegionId != 0)
            for (std::size_t i = 0; i < feed.regionRecords.size(); ++i)
                if (feed.regionRecords[i].id == feed.selectedRegionId)
                {
                    ensureLaneVisible (trackIndexOfRegion (feed.regionRecords[i]));
                    break;
                }
        repaint();
    }

    // 2026-12-10 (CAP-11/D12): the lane's counted-dropout readout. Empty when
    // the lane has never starved; "<n> DROP" once it has - a dropout is never
    // silent (the engine counts one per contiguous starvation span).
    [[nodiscard]] gc::String laneDropText (int index) const
    {
        if (index < 0 || index >= (int) feed.trackUnderruns.size())
            return {};
        const auto drops = feed.trackUnderruns[(std::size_t) index];
        return drops > 0 ? gc::String ((int) drops) + " DROP" : gc::String();
    }

private:
    // The open card's Feed rebuild (the region's doc mirror + the shells'
    // peak cache + the bar-grid domain — called on any feed change that can
    // move the card's fields, including a tempo-only `barFrames` change).
    void refreshRegionCard()    {
        if (feed.selectedRegionId != 0)
        {
            regionCard.setVisible (true);
            for (std::size_t i = 0; i < feed.regionRecords.size(); ++i)
                if (feed.regionRecords[i].id == feed.selectedRegionId)
                {
                    RegionCard::Feed cardFeed;
                    cardFeed.region = feed.regionRecords[i];
                    cardFeed.peaks = i < feed.regionPeaks.size() ? feed.regionPeaks[i] : std::array<float, 64> {};
                    cardFeed.sourceFramesTotal = i < feed.regionSourceTotals.size()
                                                     ? feed.regionSourceTotals[i]
                                                     : feed.regionRecords[i].sourceOffsetFrames
                                                           + feed.regionRecords[i].sourceLengthFrames;
                    cardFeed.regionFramesTotal = (std::int64_t) feed.regionRecords[i].lengthBars * feed.barFrames;
                    regionCard.setFeed (cardFeed);
                    break;
                }
        }
        else
        {
            regionCard.setVisible (false);
        }
    }

    // Story 17 (DG1): the selected span follows its doc mirror — a drag or a
    // card commit moves it, and the feed's new start re-seeds the selection.
    // If the span leaves the feed, the selection clears and the card closes.
    void refreshSpanCard()
    {
        if (selectedSpanClipId_ == 0)
        {
            spanCard.setVisible (false);
            return;
        }
        if (feed.selectedRegionId != 0)
        {
            // One editor card at a time: the region selection owns the overlay.
            spanCard.setVisible (false);
            return;
        }
        // A moved span is followed only when the clip has exactly ONE span —
        // with siblings, a removed/moved selection clears rather than silently
        // re-targeting a span the user did not pick.
        int spansForClip = 0;
        for (int i = 0; i < feed.arrange.spanCount; ++i)
            if (toProjectSpan (feed.arrange.spans[(std::size_t) i]).clipId == selectedSpanClipId_)
                ++spansForClip;

        bool hasFound = false;
        gc::core::project::ArrangementSpan found {};
        for (int i = 0; i < feed.arrange.spanCount; ++i)
        {
            const auto span = toProjectSpan (feed.arrange.spans[(std::size_t) i]);
            if (span.clipId != selectedSpanClipId_)
                continue;
            if (span.startBar == selectedSpanStart_)
            {
                found = span;
                hasFound = true;
                break;
            }
            if (! hasFound && spansForClip == 1)
            {
                found = span;   // the clip's only span moved: follow its new start
                hasFound = true;
            }
        }
        if (! hasFound)
        {
            clearSpanSelection();
            return;
        }
        selectedSpanStart_ = found.startBar;
        SpanCard::Feed cardFeed;
        cardFeed.span = found;
        cardFeed.clipName = clipName (found.clipId);
        spanCard.setFeed (cardFeed);
        spanCard.setVisible (true);
    }

    void clearSpanSelection() noexcept
    {
        selectedSpanClipId_ = 0;
        selectedSpanStart_ = 0;
        spanCard.setVisible (false);
    }

    void selectSpan (const gc::core::project::ArrangementSpan& span)
    {
        // The region card and the span card share the overlay: opening a span
        // clears the region selection through the shell (its one home).
        if (feed.selectedRegionId != 0)
            listener.arrangeRegionSelected (0);
        selectedSpanClipId_ = span.clipId;
        selectedSpanStart_ = span.startBar;
        refreshSpanCard();
        ensureLaneVisible (trackIndexOfSpan (span.clipId));
        repaint();
    }

public:

    //==========================================================================
    // Layout geometry, computed once per resize — shared with the headless
    // tests (the Mixer::Geometry pattern).
    //==========================================================================
    struct Geometry
    {
        static constexpr int headerH = 44;          // the play toggle row clears 44 dp
        static constexpr int rulerH = 24;           // the numbered bar ruler
        static constexpr int laneH = 44;            // a lane clears the touch target
        static constexpr int nameW = 76;            // the lane's name cell
        static constexpr int edgeDragPx = 8;        // the resize edge's hit width
        static constexpr int removeZonePx = 14;     // the selected span's remove zone
        static constexpr int streamChipW = 34;      // the stream-state chip (D12)
        static constexpr int cardRowH = 48;         // a card row clears 44 dp
        static constexpr int cardWaveH = 96;        // the card's waveform strip
        // Story 17 (DG1): a 1-bar item is 1 px wide on the 256-bar overview;
        // its hit target is widened to a touchable minimum (clamped to the
        // lane body's x range) so it can at least be SELECTED there — the
        // card's steppers then do the bar-precise work.
        static constexpr int minHitW = 44;

        int trackCount = 0;
        int width = 0;
        int height = 0;
        int overlayTop = 0;    // the lowest open card's top (0 = none); the lane viewport ends here
        int laneScroll = 0;    // UI-transient vertical lane scroll, clamped to maxLaneScroll()

        // Story 24: the lanes live in a viewport that ends at an open card's top
        // and scroll vertically inside it; the track-name column is the handle.
        static constexpr int laneStackTop() { return headerH + rulerH; }
        [[nodiscard]] int laneStackHeight() const { return trackCount * laneH; }
        [[nodiscard]] juce::Rectangle<int> laneViewport() const
        {
            return { 0, laneStackTop(), width,
                     gc::maxOf (0, (overlayTop > 0 ? overlayTop : height) - laneStackTop()) };
        }
        [[nodiscard]] int maxLaneScroll() const
        {
            return gc::maxOf (0, laneStackHeight() - laneViewport().getHeight());
        }
        [[nodiscard]] int clampedLaneScroll (int s) const { return gc::clamp (0, maxLaneScroll(), s); }
        [[nodiscard]] int laneY (int index) const { return laneStackTop() + index * laneH - laneScroll; }
        // Story 31 (D31-d): the lane scroll bar sits at the right edge of the
        // name column with a thumb at least 44 px tall; it exists only when
        // the lane stack is taller than the lane viewport.
        [[nodiscard]] bool lanesScrollable() const { return maxLaneScroll() > 0; }
        [[nodiscard]] juce::Rectangle<int> laneScrollTrack() const
        {
            const auto viewport = laneViewport();
            return { nameW - 4, viewport.getY(), 4, viewport.getHeight() };
        }
        [[nodiscard]] juce::Rectangle<int> laneScrollThumb() const
        {
            const auto viewport = laneViewport();
            const int stackH = gc::maxOf (1, laneStackHeight());
            const int thumbH = gc::minOf (viewport.getHeight(),
                                           gc::maxOf (44, viewport.getHeight() * viewport.getHeight() / stackH));
            const int maxScroll = maxLaneScroll();
            const int travel = gc::maxOf (0, viewport.getHeight() - thumbH);
            const int y = viewport.getY() + (maxScroll > 0 ? laneScroll * travel / maxScroll : 0);
            return { nameW - 4, y, 4, thumbH };
        }

        [[nodiscard]] juce::Rectangle<int> header() const { return { 0, 0, width, headerH }; }
        [[nodiscard]] juce::Rectangle<int> playToggle() const
        {
            return header().removeFromLeft (110).reduced (2, 4);
        }
        // Story 16: the Export card's header toggle (>= 44 dp; the header row).
        static constexpr int exportToggleW = 110;
        [[nodiscard]] juce::Rectangle<int> exportToggle() const
        {
            return header().removeFromRight (exportToggleW).reduced (2, 0);
        }
        [[nodiscard]] juce::Rectangle<int> ruler() const
        {
            return { nameW, headerH, gc::maxOf (1, width - nameW), rulerH };
        }
        // The visible lanes (story 24: the lane viewport scrolls vertically
        // above an open card; the geometry lays out all 8 and the paint clips).
        [[nodiscard]] int laneCount() const { return trackCount; }
        [[nodiscard]] juce::Rectangle<int> lane (int index) const
        {
            return { 0, laneY (index), width, laneH };
        }
        [[nodiscard]] juce::Rectangle<int> laneName (int index) const
        {
            return lane (index).removeFromLeft (nameW).reduced (2, 4);
        }
        [[nodiscard]] juce::Rectangle<int> laneStreamChip (int index) const
        {
            return laneName (index).removeFromRight (streamChipW).reduced (1, 8);
        }
        [[nodiscard]] juce::Rectangle<int> laneBody (int index) const
        {
            return { nameW, laneY (index),
                     gc::maxOf (1, width - nameW), laneH };
        }
        // One bar's x span inside the lane body (all kMaxArrangementBars fit —
        // no horizontal scroll, |5).
        [[nodiscard]] int barWidth() const { return gc::maxOf (1, (width - nameW) / gc::core::kMaxArrangementBars); }
        [[nodiscard]] int barToX (int bar) const { return nameW + bar * barWidth(); }
        [[nodiscard]] int xToBar (int x) const
        {
            return gc::clamp (0, gc::core::kMaxArrangementBars - 1, (x - nameW) / barWidth());
        }
        [[nodiscard]] juce::Rectangle<int> spanRect (int trackIndex, int startBar, int endBar) const
        {
            return { barToX (startBar), lane (trackIndex).getY() + 2,
                     gc::maxOf (1, (endBar - startBar) * barWidth()), laneH - 4 };
        }
        [[nodiscard]] juce::Rectangle<int> regionRect (int trackIndex, int startBar, int lengthBars) const
        {
            return { barToX (startBar), lane (trackIndex).getY() + 2,
                     gc::maxOf (1, lengthBars * barWidth()), laneH - 4 };
        }
        // A hit rect widened to the minimum touch width, clamped to the lane
        // body (one hit test for spans and regions — story 17 DG1).
        [[nodiscard]] juce::Rectangle<int> hitRect (juce::Rectangle<int> rect, int laneIndex) const
        {
            const auto body = laneBody (laneIndex);
            const int centre = rect.getCentreX();
            const int w = gc::maxOf (minHitW, rect.getWidth());
            int x = centre - w / 2;
            x = gc::clamp (body.getX(), gc::maxOf (body.getX(), body.getRight() - w), x);
            return { x, rect.getY(), w, rect.getHeight() };
        }
        // Story 31 (D31-a): the selected region's resize grip is the right
        // edgeDragPx of its widened hit rect - painted where it is hit.
        [[nodiscard]] juce::Rectangle<int> regionGrip (juce::Rectangle<int> rawRect, int laneIndex) const
        {
            return hitRect (rawRect, laneIndex).removeFromRight (edgeDragPx);
        }
        // The region card overlays the lane area's bottom (the editor-card
        // precedent; it never scrolls horizontally). Story 17 adds the START
        // row (six 48 dp rows + the waveform strip).
        [[nodiscard]] juce::Rectangle<int> cardRect() const
        {
            constexpr int cardH = 6 * cardRowH + cardWaveH;
            return { 8, gc::maxOf (8, height - cardH - 8), gc::maxOf (336, width - 16), cardH };
        }
        // Story 17: the span card (three 48 dp rows) overlays the same area.
        [[nodiscard]] juce::Rectangle<int> spanCardRect() const
        {
            constexpr int cardH = 3 * SpanCard::rowH;
            return { 8, gc::maxOf (8, height - cardH - 8), gc::maxOf (336, width - 16), cardH };
        }
        // Story 16: the Export card overlays the same lane area (5 rows).
        [[nodiscard]] juce::Rectangle<int> exportCardRect() const
        {
            constexpr int cardH = 5 * ExportCard::rowH;
            return { 8, gc::maxOf (8, height - cardH - 8), gc::maxOf (320, width - 16), cardH };
        }
    };

    [[nodiscard]] Geometry geometry() const
    {
        Geometry g;
        g.trackCount = (int) feed.trackIds.size();
        g.width = getWidth();
        g.height = getHeight();
        const auto includeCardTop = [&g] (int top)
        {
            g.overlayTop = g.overlayTop == 0 ? top : gc::minOf (g.overlayTop, top);
        };
        if (regionCard.isVisible())
            includeCardTop (g.cardRect().getY());
        if (spanCard.isVisible())
            includeCardTop (g.spanCardRect().getY());
        if (exportOpen_)
            includeCardTop (g.exportCardRect().getY());
        if (g.overlayTop == 0)
            laneScroll_ = 0;   // Story 24 QA: no open card returns the lanes to the top
        g.laneScroll = g.clampedLaneScroll (laneScroll_);
        return g;
    }

    // Story 24: the vertical lane scroll's observed state (the headless tests'
    // pin; the shells need none of this).
    [[nodiscard]] int laneScroll() const noexcept { return geometry().laneScroll; }

    // Story 31 (D31-e): the header hint text - the full hint when it fits
    // (748 px and wider), the short hint on narrow widths when the lanes
    // scroll, otherwise nothing.
    [[nodiscard]] gc::String headerHintText() const
    {
        // Story 31 QA: the full hint is ~90 characters; the story-24/31 hint
        // rect is width - 416 (reduced 4) wide. The short hint takes over
        // whenever that rect is too narrow for the full line even at the
        // fitted scale (width < 724), and a shell hint/refusal always wins.
        // On the narrow header the idle capture readout is replaced by the
        // short hint - but an ARMED/CAPTURING state keeps the readout instead
        // (the capture state must stay visible).
        const bool narrow = geometry().width - 416 < 308;
        if (narrow)
        {
            if (feed.hint.isNotEmpty())
                return feed.hint;
            if (geometry().lanesScrollable() && ! (feed.captureActive || feed.captureArmed))
                return gc::String ("drag names to scroll");
            return {};
        }
        return feed.hint.isNotEmpty()
                   ? feed.hint
                   : gc::String ("tap a lane to place the selected clip | drag to move | drag the edge to resize | X removes");
    }

    // Story 31 follow-up (cover hands-check): the hint's paint rect and whether
    // the capture readout is painted (hidden while the narrow short hint shows,
    // so the two never overprint in the shared header band).
    [[nodiscard]] juce::Rectangle<int> headerHintRect() const
    {
        const auto g = geometry();
        if (g.width - 416 < 308)
            return g.header().withTrimmedLeft (116).withTrimmedRight (116);
        return g.header().withTrimmedLeft (300).withTrimmedRight (116).reduced (4, 0);
    }
    [[nodiscard]] bool headerCaptureReadoutVisible() const
    {
        return ! (geometry().width - 416 < 308 && headerHintText().isNotEmpty());
    }

    // The span/region the gestures currently target (the tests' readout;
    // null = none).
    [[nodiscard]] const gc::core::project::ArrangementSpan* draggedSpan() const { return dragActive ? &dragSpan : nullptr; }
    [[nodiscard]] const gc::core::project::AudioRegion* draggedRegion() const { return regionDragActive ? &dragRegion : nullptr; }
    // Story 31: the resize gesture's readout (the grip drag).
    [[nodiscard]] bool regionResizeInProgress() const noexcept { return regionResizeActive; }
    // The card children (the headless tests drive their gestures by position).
    [[nodiscard]] RegionCard& card() noexcept { return regionCard; }
    [[nodiscard]] SpanCard& spanCardEditor() noexcept { return spanCard; }
    [[nodiscard]] bool spanCardVisible() const noexcept { return spanCard.isVisible(); }
    [[nodiscard]] std::int64_t selectedSpanClipId() const noexcept { return selectedSpanClipId_; }
    [[nodiscard]] int selectedSpanStartBar() const noexcept { return selectedSpanStart_; }
    // Story 16: the Export card child + its open state (the tests drive it).
    [[nodiscard]] ExportCard& exportCard() noexcept { return exportCardPanel; }
    [[nodiscard]] bool exportOpen() const noexcept { return exportOpen_; }

    //==========================================================================
    // juce::Component
    //==========================================================================
    void paint (juce::Graphics& g) override;
    void resized() override
    {
        // Story 24: closing a card returns the lanes to the top (the clamp
        // runs before the bounds are laid out).
        laneScroll_ = geometry().laneScroll;
        regionCard.setBounds (geometry().cardRect());
        spanCard.setBounds (geometry().spanCardRect());
        exportCardPanel.setBounds (geometry().exportCardRect());
        exportCardPanel.setVisible (exportOpen_);
        repaint();
    }

    void mouseDown (const juce::MouseEvent& event) override
    {
        const auto position = event.position.toInt();
        const auto g = geometry();
        tapSpanPending = false;

        // Story 16: the Export card's header toggle (a UI-transient open/close).
        if (g.exportToggle().contains (position))
        {
            exportOpen_ = ! exportOpen_;
            exportCardPanel.setVisible (exportOpen_);
            laneScroll_ = geometry().laneScroll;
            repaint();
            return;
        }

        // The card overlays the pane: its own mouse handling runs first (the
        // child's events do not reach the pane).
        if (regionCard.isVisible() && g.cardRect().contains (position))
            return;

        // Story 24: the track-name column is the vertical lane scroll handle
        // (the lane viewport ends above an open card). A press here never
        // reaches the lane body, so a name-cell tap can never place a clip.
        if (position.x < Geometry::nameW && g.laneViewport().contains (position))
        {
            laneScrollDrag_ = true;
            laneScrollDragStartY_ = position.y;
            laneScrollDragStartScroll_ = laneScroll_;
            return;
        }

        // The arrangement-play toggle (an explicit target state — the shell
        // derives the target from the FED state (the commanded overlay's one
        // home, AD-24)).
        if (g.playToggle().contains (position))
        {
            listener.arrangePlaySet (! feed.arrange.arrangementPlay);
            return;
        }

        // 2026-12-10: the bar ruler is the LOCATE surface - a tap puts the
        // playhead on that bar (the engine's integer bar grid; the shell
        // converts, one locate op, no doc change, no undo entry). Stop
        // preserves the position by design (AD-4), so without this a touch
        // user had no way back to the start of the timeline.
        if (g.ruler().contains (position))
        {
            listener.arrangeLocateRequested (g.xToBar (position.x));
            return;
        }

        const int laneIndex = laneAt (position);
        if (laneIndex < 0)
            return;

        // Story 15/31 (D31-b, D31-c): the REGIONS in three passes - (1) the
        // selected region's remove zone and resize grip (the X is live
        // whenever painted), (2) raw rects (later regions first), (3) the
        // widened hit rects (later regions first).
        const auto startRegionMove = [&] (const gc::core::project::AudioRegion& region)
        {
            regionDragActive = true;
            dragRegion = region;
            dragRegionAnchorBar = g.xToBar (position.x) - region.startBar;
            dragRegionPreviewBar = region.startBar;
            dragRegionMoved = false;
            repaint();
        };
        for (int i = (int) feed.regionRecords.size() - 1; i >= 0; --i)
        {
            const auto& region = feed.regionRecords[(std::size_t) i];
            if (region.id != feed.selectedRegionId || trackIndexOfRegion (region) != laneIndex)
                continue;
            const auto rawRect = g.regionRect (laneIndex, region.startBar, region.lengthBars);
            auto zone = rawRect;
            if (zone.removeFromLeft (Geometry::removeZonePx).contains (position))
            {
                listener.arrangeRegionRemove (region);
                return;
            }
            if (g.regionGrip (rawRect, laneIndex).contains (position))
            {
                regionResizeActive = true;
                dragRegion = region;
                dragRegionLengthPreview = region.lengthBars;
                return;
            }
        }
        for (int i = (int) feed.regionRecords.size() - 1; i >= 0; --i)
        {
            const auto& region = feed.regionRecords[(std::size_t) i];
            if (trackIndexOfRegion (region) != laneIndex)
                continue;
            if (g.regionRect (laneIndex, region.startBar, region.lengthBars).contains (position))
            {
                startRegionMove (region);
                return;
            }
        }
        for (int i = (int) feed.regionRecords.size() - 1; i >= 0; --i)
        {
            const auto& region = feed.regionRecords[(std::size_t) i];
            if (trackIndexOfRegion (region) != laneIndex)
                continue;
            const auto rawRect = g.regionRect (laneIndex, region.startBar, region.lengthBars);
            if (g.hitRect (rawRect, laneIndex).contains (position))
            {
                startRegionMove (region);
                return;
            }
        }

        // Story 14's clip-span gestures: the selected span's remove zone, the
        // resize edges, then the move bodies (later spans hit first).
        for (int i = feed.arrange.spanCount - 1; i >= 0; --i)
        {
            const auto span = toProjectSpan (feed.arrange.spans[(std::size_t) i]);
            const int spanTrack = trackIndexOfSpan (span.clipId);
            if (spanTrack != laneIndex)
                continue;
            const auto rawRect = g.spanRect (spanTrack, span.startBar, span.endBar);
            auto rect = rawRect;
            const bool wideEnough = rawRect.getWidth() >= Geometry::minHitW;
            if (span.clipId == feed.selectedClipId && wideEnough)
            {
                // The remove zone (the selected span's left-edge cross).
                if (rect.removeFromLeft (Geometry::removeZonePx).contains (position))
                {
                    listener.arrangeSpanRemove (span);
                    return;
                }
                // The resize edge (the right edge drag).
                if (rect.removeFromRight (Geometry::edgeDragPx).contains (position))
                {
                    dragActive = true;
                    dragSpan = span;
                    dragMode = DragMode::resize;
                    dragAnchorBar = position.x;
                    return;
                }
            }
            if (g.hitRect (rawRect, spanTrack).contains (position))
            {
                // Story 17: a tap (no drag) selects the span and opens the
                // span card; a drag still moves it. A 1 px span is reachable
                // through the widened hit rect.
                dragActive = true;
                dragSpan = span;
                dragMode = DragMode::move;
                dragAnchorBar = g.xToBar (position.x) - span.startBar;
                tapSpan = span;
                tapSpanPending = true;
                return;
            }
        }

        // The empty-lane place gesture (D6): a tap needs a selected clip (the
        // last-touched session slot); none = the refusal names it (the shell
        // logs and the hint carries it).
        if (feed.selectedClipId == 0)
            return;
        const int startBar = g.xToBar (position.x);
        const int lengthBars = selectedClipLength();
        dragActive = true;
        dragSpan = gc::core::project::ArrangementSpan {};
        dragSpan.clipId = feed.selectedClipId;
        dragSpan.startBar = startBar;
        dragSpan.endBar = gc::minOf (gc::core::kMaxArrangementBars, startBar + lengthBars);
        dragMode = DragMode::place;
        dragAnchorBar = 0;
        repaint();
    }

    void mouseDrag (const juce::MouseEvent& event) override
    {
        if (laneScrollDrag_)
        {
            const auto g = geometry();
            const int delta = laneScrollDragStartY_ - event.position.toInt().y;
            const int newScroll = g.clampedLaneScroll (laneScrollDragStartScroll_ + delta);
            if (newScroll != laneScroll_)
            {
                laneScroll_ = newScroll;
                repaint();
            }
            return;
        }
        if (regionResizeActive)
        {
            const auto g = geometry();
            // The right edge sits at bar B when the region covers [start, B];
            // the length is B - start + 1, clamped to the budget and the
            // timeline's end.
            dragRegionLengthPreview = gc::clamp (gc::core::kMinRegionLengthBars,
                                                     gc::core::kMaxArrangementBars - dragRegion.startBar,
                                                     g.xToBar (event.position.toInt().x) + 1 - dragRegion.startBar);
            repaint();
            return;
        }
        if (regionDragActive)
        {
            const auto g = geometry();
            const int newStart = gc::clamp (0, gc::core::kMaxArrangementBars - (int) dragRegion.lengthBars,
                                               g.xToBar (event.position.toInt().x) - dragRegionAnchorBar);
            if (newStart != dragRegion.startBar)
                dragRegionMoved = true;
            dragRegionPreviewBar = newStart;
            repaint();
            return;
        }
        if (! dragActive)
            return;
        const auto g = geometry();
        if (dragMode == DragMode::move)
        {
            const int newStart = gc::clamp (0, gc::core::kMaxArrangementBars - 1, g.xToBar (event.position.toInt().x) - dragAnchorBar);
            const int spanLength = dragSpan.endBar - dragSpan.startBar;
            dragPreviewStart = newStart;
            dragPreviewEnd = gc::minOf (gc::core::kMaxArrangementBars, newStart + spanLength);
        }
        else if (dragMode == DragMode::resize)
        {
            const int newEnd = gc::clamp (dragSpan.startBar + 1, gc::core::kMaxArrangementBars, g.xToBar (event.position.toInt().x) + 1);
            dragPreviewEnd = newEnd;
        }
        else if (dragMode == DragMode::place)
        {
            // The place's span follows the tap position (the end is the
            // selected clip's length).
            const int startBar = g.xToBar (event.position.toInt().x);
            const int lengthBars = gc::maxOf (1, dragSpan.endBar - dragSpan.startBar);
            dragPreviewStart = startBar;
            dragPreviewEnd = gc::minOf (gc::core::kMaxArrangementBars, startBar + lengthBars);
        }
        repaint();
    }

    void mouseUp (const juce::MouseEvent& event) override
    {
        if (laneScrollDrag_)
        {
            laneScrollDrag_ = false;
            return;
        }
        if (regionResizeActive)
        {
            regionResizeActive = false;
            if (dragRegionLengthPreview != dragRegion.lengthBars)
            {
                auto after = dragRegion;
                after.lengthBars = dragRegionLengthPreview;
                listener.arrangeRegionEdit (dragRegion, after);   // ONE SetRegionCommand
            }
            repaint();
            return;
        }
        if (regionDragActive)
        {
            regionDragActive = false;
            const bool tapped = ! dragRegionMoved && event.getDistanceFromDragStart() <= 2;
            if (tapped)
            {
                // The tap: selection + the card opens (D7).
                listener.arrangeRegionSelected (dragRegion.id);
                ensureLaneVisible (trackIndexOfRegion (dragRegion));
                repaint();
                return;
            }
            const int newStart = dragRegionPreviewBar;
            dragRegionPreviewBar = 0;
            if (newStart == dragRegion.startBar)
            {
                // An unchanged move commits nothing.
                repaint();
                return;
            }
            listener.arrangeRegionMove (dragRegion, newStart);
            repaint();
            return;
        }
        if (! dragActive)
            return;
        const auto g = geometry();
        const bool dragged = event.getDistanceFromDragStart() > 2;
        const bool spanTap = tapSpanPending && dragMode == DragMode::move;
        const auto tappedSpan = tapSpan;
        tapSpanPending = false;
        dragActive = false;

        // Story 17 (DG1): a tap on a span selects it and opens the span card
        // (the tiny-overview reachability path). An unchanged move commits
        // nothing, exactly as before.
        if (spanTap && ! dragged)
        {
            dragMode = DragMode::none;
            dragPreviewStart = 0;
            dragPreviewEnd = 0;
            selectSpan (tappedSpan);
            return;
        }

        if (dragMode == DragMode::place)
        {
            const bool previewActive = dragPreviewStart > 0 || dragPreviewEnd > 0;
            const int startBar = previewActive ? dragPreviewStart : dragSpan.startBar;
            const int endBar = previewActive ? dragPreviewEnd : dragSpan.endBar;
            dragPreviewStart = 0;
            dragPreviewEnd = 0;
            dragMode = DragMode::none;
            // A tap (not a drag) still places at the tap position (D6).
            const int finalStart = dragged ? startBar : g.xToBar (event.position.toInt().x);
            const int lengthBars = gc::maxOf (1, endBar - startBar);
            listener.arrangeSpanPlace (dragSpan.clipId, finalStart,
                                       gc::minOf (gc::core::kMaxArrangementBars, finalStart + lengthBars));
            repaint();
            return;
        }

        if (dragMode == DragMode::move)
        {
            const bool previewActive = dragPreviewStart > 0 || dragPreviewEnd > 0;
            const int newStart = previewActive ? dragPreviewStart : dragSpan.startBar;
            const int newEnd = previewActive ? dragPreviewEnd : dragSpan.endBar;
            dragPreviewStart = 0;
            dragPreviewEnd = 0;
            dragMode = DragMode::none;
            // An unchanged move commits nothing (the shell filters the
            // identity).
            if (newStart == dragSpan.startBar && newEnd == dragSpan.endBar)
            {
                repaint();
                return;
            }
            listener.arrangeSpanMove (dragSpan, newStart, newEnd);
            repaint();
            return;
        }

        if (dragMode == DragMode::resize)
        {
            const int newEnd = dragPreviewEnd > 0 ? dragPreviewEnd : dragSpan.endBar;
            dragPreviewStart = 0;
            dragPreviewEnd = 0;
            dragMode = DragMode::none;
            if (newEnd == dragSpan.endBar)
            {
                repaint();
                return;
            }
            listener.arrangeSpanResize (dragSpan, newEnd);
            repaint();
            return;
        }
        dragMode = DragMode::none;
    }

    // Story 24: the lanes scroll vertically inside the viewport when a card is
    // open; the wheel sign matches the Sequencer's note-axis handler.
    void mouseWheelMove (const juce::MouseEvent& event, const juce::MouseWheelDetails& wheel) override
    {
        gc::ignoreUnused (event);
        const auto g = geometry();
        const int newScroll = g.clampedLaneScroll (laneScroll_ + (int) (-wheel.deltaY * 240.0f));
        if (newScroll == laneScroll_)
            return;
        laneScroll_ = newScroll;
        repaint();
    }

private:
    enum class DragMode { none, place, move, resize };

    // The card's forward: the card's ONE listener is the pane's shell
    // listener (the pane hosts the card; the gestures reach the shell
    // unchanged).
    struct CardForward final : RegionCard::CardListener
    {
        explicit CardForward (Listener& listenerIn) : listener (listenerIn) {}
        void arrangeRegionEdit (const gc::core::project::AudioRegion& before,
                                const gc::core::project::AudioRegion& after) override
        {
            listener.arrangeRegionEdit (before, after);
        }
        void arrangeRegionRemove (const gc::core::project::AudioRegion& region) override
        {
            listener.arrangeRegionRemove (region);
        }
        Listener& listener;
    };

    // Story 16: the Export card's forward — the pane owns the UI-transient
    // choice and the open state; the shell owns the render (the start/cancel
    // gestures reach it verbatim).
    struct ExportForward final : ExportCard::CardListener
    {
        explicit ExportForward (ArrangeTimeline& paneIn) : pane (paneIn) {}
        void exportChoiceChanged (bool stems, int bitDepth, int sampleRateHz) override
        {
            pane.applyExportChoice (stems, bitDepth, sampleRateHz);
        }
        void exportStartRequested() override
        {
            pane.listener.arrangeExportRequested (pane.exportStems_, pane.exportBitDepth_, pane.exportRate_);
        }
        void exportCancelRequested() override { pane.listener.arrangeExportCancelled(); }
        void exportCloseRequested() override
        {
            pane.exportOpen_ = false;
            pane.exportCardPanel.setVisible (false);
            pane.laneScroll_ = pane.geometry().laneScroll;
            pane.repaint();
        }
        ArrangeTimeline& pane;
    };

    // The feed's span row → the project shape (the listeners' surface).
    [[nodiscard]] static gc::core::project::ArrangementSpan toProjectSpan (const gc::core::engine::ArrangeSpanRow& row)
    {
        gc::core::project::ArrangementSpan span;
        span.clipId = row.clipId;
        span.startBar = row.startBar;
        span.endBar = row.endBar;
        return span;
    }

    [[nodiscard]] int laneAt (juce::Point<int> position) const
    {
        const auto g = geometry();
        if (! g.laneViewport().contains (position))
            return -1;
        for (int i = 0; i < g.laneCount(); ++i)
            if (g.lane (i).contains (position))
                return i;
        return -1;
    }

    // Story 24: the minimal scroll that brings a lane fully into the viewport,
    // clamped (called when a region or span card opens).
    void ensureLaneVisible (int laneIndex)
    {
        const auto g = geometry();
        if (laneIndex < 0 || laneIndex >= g.laneCount())
            return;
        const auto viewport = g.laneViewport();
        const int top = g.laneY (laneIndex);
        const int bottom = top + Geometry::laneH;
        int target = g.laneScroll;
        if (top < viewport.getY())
            target -= viewport.getY() - top;
        else if (bottom > viewport.getBottom())
            target += bottom - viewport.getBottom();
        target = g.clampedLaneScroll (target);
        if (target != laneScroll_)
        {
            laneScroll_ = target;
            repaint();
        }
    }

    [[nodiscard]] int trackIndexOfSpan (std::int64_t clipId) const
    {
        for (std::size_t i = 0; i < feed.clipIds.size(); ++i)
            if (feed.clipIds[i] == clipId)
            {
                for (std::size_t t = 0; t < feed.trackIds.size(); ++t)
                    if (feed.trackIds[t] == feed.clipTracks[i])
                        return (int) t;
                break;
            }
        return -1;
    }

    [[nodiscard]] int trackIndexOfRegion (const gc::core::project::AudioRegion& region) const
    {
        for (std::size_t t = 0; t < feed.trackIds.size(); ++t)
            if (feed.trackIds[t] == region.trackId)
                return (int) t;
        return -1;
    }

    [[nodiscard]] int selectedClipLength() const
    {
        for (std::size_t i = 0; i < feed.clipIds.size(); ++i)
            if (feed.clipIds[i] == feed.selectedClipId)
                return gc::maxOf (1, (int) feed.clipLengths[i]);
        return 1;
    }

    [[nodiscard]] gc::String clipName (std::int64_t clipId) const
    {
        for (std::size_t i = 0; i < feed.clipIds.size(); ++i)
            if (feed.clipIds[i] == clipId)
                return feed.clipNames[(int) i];
        return {};
    }

    // Story 16: the pane's Export choice (UI-transient) folded into the card's
    // state with the shell's busy/progress/result.
    void applyExportChoice (bool stems, int bitDepth, int sampleRateHz)
    {
        exportStems_ = stems;
        exportBitDepth_ = bitDepth;
        exportRate_ = sampleRateHz;
        refreshExportCard();
    }

    void refreshExportCard()
    {
        ExportCard::State state;
        state.stems = exportStems_;
        state.bitDepth = exportBitDepth_;
        state.sampleRateHz = exportRate_;
        state.busy = feed.exportState.busy;
        state.done = feed.exportState.done;
        state.framesDone = feed.exportState.framesDone;
        state.framesTotal = feed.exportState.framesTotal;
        state.filesWritten = feed.exportState.filesWritten;
        state.message = feed.exportState.message;
        exportCardPanel.setState (state);
    }

    Listener& listener;
    CardForward cardForward;
    RegionCard regionCard;
    SpanCard spanCard;
    // Story 17: the selected span (UI-transient; the pane owns it — AD-24) and
    // the tap-vs-drag latch.
    std::int64_t selectedSpanClipId_ = 0;
    int selectedSpanStart_ = 0;
    gc::core::project::ArrangementSpan tapSpan {};
    bool tapSpanPending = false;
    ExportForward exportForward;
    ExportCard exportCardPanel;
    // Story 16: the Export card's UI-transient choice + open state.
    bool exportOpen_ = false;
    bool exportStems_ = false;
    int exportBitDepth_ = gc::core::kExportBitDepth24;
    int exportRate_ = gc::core::kExportRate48000;
    Feed feed {};
    bool dragActive = false;
    DragMode dragMode = DragMode::none;
    gc::core::project::ArrangementSpan dragSpan {};
    int dragAnchorBar = 0;
    int dragPreviewStart = 0;
    int dragPreviewEnd = 0;

    // Story 15: the region drag state.
    bool regionDragActive = false;
    bool regionResizeActive = false;   // 2026-12-10: the lane's right-edge resize (hands-check W91)
    int dragRegionLengthPreview = 0;
    gc::core::project::AudioRegion dragRegion {};
    int dragRegionAnchorBar = 0;
    int dragRegionPreviewBar = 0;
    bool dragRegionMoved = false;

    // Story 24: the lane viewport's vertical scroll (UI-transient, AD-24) and
    // its name-column drag handle. Mutable: geometry() resets it lazily when
    // no card is open (closing a card returns the lanes to the top).
    mutable int laneScroll_ = 0;
    bool laneScrollDrag_ = false;
    int laneScrollDragStartY_ = 0;
    int laneScrollDragStartScroll_ = 0;

    [[nodiscard]] std::int64_t dragLaneTrackId() const;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ArrangeTimeline)
};
} // namespace gc::ui

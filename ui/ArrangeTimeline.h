#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include <array>
#include <cstdint>
#include <vector>

#include "Constants.h"
#include "engine/Telemetry.h"
#include "project/ProjectDoc.h"
#include "ui/AssignPane.h"   // PadUiColours — the shared tokens (§2)

namespace gc::ui
{
//==============================================================================
// Story 14 (AD-1/UI-framework §3): the shared ArrangeTimeline — the Arrange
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
// width — no horizontal scroll anywhere (§5; the vertical lane scroll on the
// cover is the pane host's).
//
// Story 16 (CAP-13/AD-16): the EXPORT CARD lives inside this pane (ui-framework
// §1 — export is not a tab). A header toggle opens the card overlay: mix or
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
        juce::StringArray trackNames;
        // The clip list (the selected clip's lengthBars and the span names;
        // clipTracks runs parallel — the clip's trackId is the lane, D6).
        std::vector<std::int64_t> clipIds;
        juce::StringArray clipNames;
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
        std::int64_t barFrames = 0;            // Transport::barLengthSamples at the current rate/tempo
        std::int64_t selectedRegionId = 0;     // UI-transient (AD-24)
        juce::String hint;                     // the shell's refusal/hint line (empty = none)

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
            juce::String message;              // result/refusal text (empty while busy)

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
            if (nameField.getText() != cardFeed.region.name)
                nameField.setText (cardFeed.region.name, juce::dontSendNotification);
            repaint();
        }

        [[nodiscard]] const Feed& feed() const noexcept { return cardFeed; }

        //======================================================================
        // Geometry (the tests drive the gestures by position; ≥ 44 dp rows).
        //======================================================================
        [[nodiscard]] juce::Rectangle<int> nameRow() const { return getLocalBounds().removeFromTop (rowH()).reduced (8, 0); }
        [[nodiscard]] juce::Rectangle<int> lengthRow() const { return getLocalBounds().withTrimmedTop (rowH()).removeFromTop (rowH()).reduced (8, 0); }
        [[nodiscard]] juce::Rectangle<int> lengthMinus() const { return lengthRow().removeFromLeft (48); }
        [[nodiscard]] juce::Rectangle<int> lengthPlus() const { return lengthRow().removeFromRight (48); }
        [[nodiscard]] juce::Rectangle<int> waveStrip() const
        {
            return getLocalBounds().withTrimmedTop (2 * rowH()).removeFromTop (waveH()).reduced (8, 6);
        }
        // The fade strip: the REGION's outer edges (D8) — its own row, the
        // fade handles live at their linear positions inside it.
        [[nodiscard]] juce::Rectangle<int> fadeStrip() const
        {
            return getLocalBounds().withTrimmedTop (2 * rowH() + waveH()).removeFromTop (48).reduced (8, 6);
        }
        [[nodiscard]] int trimInX() const
        {
            const auto strip = waveStrip();
            const std::int64_t total = std::max<std::int64_t> (1, cardFeed.sourceFramesTotal);
            return strip.getX() + (int) juce::jlimit (0.0, 1.0, (double) cardFeed.region.sourceOffsetFrames / (double) total)
                                        * strip.getWidth();
        }
        [[nodiscard]] int trimOutX() const
        {
            const auto strip = waveStrip();
            const std::int64_t total = std::max<std::int64_t> (1, cardFeed.sourceFramesTotal);
            const std::int64_t out = cardFeed.region.sourceOffsetFrames + cardFeed.region.sourceLengthFrames;
            return strip.getX() + (int) juce::jlimit (0.0, 1.0, (double) out / (double) total) * strip.getWidth();
        }
        [[nodiscard]] int fadeInX() const
        {
            const auto strip = fadeStrip();
            const std::int64_t total = std::max<std::int64_t> (1, cardFeed.regionFramesTotal);
            return strip.getX() + (int) juce::jlimit (0.0, 1.0,
                                                      (double) juce::jmin (cardFeed.region.fadeInFrames, total)
                                                          / (double) total)
                                        * strip.getWidth();
        }
        [[nodiscard]] int fadeOutX() const
        {
            const auto strip = fadeStrip();
            const std::int64_t total = std::max<std::int64_t> (1, cardFeed.regionFramesTotal);
            return strip.getRight()
                       - (int) juce::jlimit (0.0, 1.0,
                                             (double) juce::jmin (cardFeed.region.fadeOutFrames, total)
                                                 / (double) total)
                                 * strip.getWidth();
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
            g.drawText ("REGION", nameRow().removeFromLeft (60), juce::Justification::centredLeft);

            // Length row (whole bars, D2 — the −/+ steppers, ONE command per tap).
            g.drawText ("LENGTH (BARS)", lengthRow().removeFromLeft (110), juce::Justification::centredLeft);
            g.setFont (juce::Font (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(), 12.0f, juce::Font::plain)));
            g.drawText (juce::String (cardFeed.region.lengthBars), lengthRow(), juce::Justification::centred);
            g.drawText (juce::String ((juce::int64) cardFeed.regionFramesTotal) + " f",
                        lengthRow(), juce::Justification::centredRight);

            // The waveform strip (the peaks cache; no decode here, D7), the
            // trim bounds (amber grips).
            auto strip = waveStrip();
            g.setColour (juce::Colour (Pad::rowStripe));
            g.fillRect (strip);
            g.setColour (juce::Colour (Pad::tierActive));
            for (int bucket = 0; bucket < 64; ++bucket)
            {
                const int x = strip.getX() + (strip.getWidth() * bucket) / 64;
                const int w = juce::jmax (1, strip.getWidth() / 64);
                const float peak = cardFeed.peaks[(std::size_t) bucket];
                if (peak <= 0.0f)
                    continue;
                const int h = (int) ((double) (strip.getHeight() / 2 - 2) * (double) juce::jlimit (0.0f, 1.0f, peak));
                const int midY = strip.getCentreY();
                g.fillRect (x, midY - h, w, h * 2);
            }
            g.setColour (juce::Colour (Pad::tierActive));
            g.drawLine ((float) trimInX(), (float) strip.getY(), (float) trimInX(), (float) strip.getBottom(), 2.0f);
            g.drawLine ((float) trimOutX(), (float) strip.getY(), (float) trimOutX(), (float) strip.getBottom(), 2.0f);
            g.setFont (10.0f);
            g.drawText ("TRIM IN/OUT", strip.removeFromBottom (14), juce::Justification::centredLeft);

            // The fade strip (the region's outer edges; the linear fades).
            auto fade = fadeStrip();
            g.setColour (juce::Colour (Pad::rowStripe));
            g.fillRect (fade);
            g.setColour (juce::Colour (Pad::tierActive).withAlpha (0.35f));
            if (fadeOutX() > fadeInX())
                g.fillRect (fadeInX(), fade.getY(), fadeOutX() - fadeInX(), fade.getHeight());
            g.setColour (juce::Colour (Pad::tierActive).withAlpha (0.7f));
            g.fillRect (fadeInX() - 1, fade.getY(), 2, fade.getHeight());
            g.fillRect (fadeOutX() - 1, fade.getY(), 2, fade.getHeight());
            g.setFont (10.0f);
            g.setColour (juce::Colour (Pad::detailText));
            g.drawText ("FADE IN/OUT", fade.removeFromBottom (14), juce::Justification::centredLeft);

            // Loop + remove.
            g.setColour (juce::Colour (cardFeed.region.loop != 0 ? Pad::buttonActive : Pad::buttonIdle));
            g.fillRect (loopCell());
            g.setColour (juce::Colour (Pad::text));
            g.setFont (12.0f);
            g.drawText (cardFeed.region.loop != 0 ? "LOOP ON" : "LOOP OFF", loopCell(), juce::Justification::centred);
            g.setColour (juce::Colour (Pad::dangerRefusal));
            g.drawText ("REMOVE", removeCell(), juce::Justification::centred);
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
                return;
            }
            if (lengthMinus().contains (position))
                commitLength (cardFeed.region.lengthBars - 1);
            else if (lengthPlus().contains (position))
                commitLength (cardFeed.region.lengthBars + 1);
            else if (loopCell().contains (position))
                commitLoop (cardFeed.region.loop == 0 ? 1 : 0);
            else if (removeCell().contains (position))
                listener.arrangeRegionRemove (cardFeed.region);
        }

        void mouseDrag (const juce::MouseEvent& event) override
        {
            if (dragging == Drag::none)
                return;
            dragFrame = frameAtX ((int) event.position.toInt().x);
            repaint();
        }

        void mouseUp (const juce::MouseEvent& event) override
        {
            if (dragging == Drag::none)
                return;
            const std::int64_t frame = frameAtX ((int) event.position.toInt().x);
            const auto before = dragBefore;
            auto after = cardFeed.region;
            const Drag kind = dragging;
            dragging = Drag::none;
            switch (kind)
            {
                case Drag::trimIn:
                    after.sourceOffsetFrames =
                        juce::jlimit (std::int64_t { 0 },
                                      after.sourceOffsetFrames + after.sourceLengthFrames - 1, frame);
                    // The in-handle drags the trim start: the length shrinks with
                    // it, so offset + length never passes the card's source total.
                    after.sourceLengthFrames =
                        juce::jlimit (std::int64_t { 1 },
                                      std::max<std::int64_t> (1, cardFeed.sourceFramesTotal - after.sourceOffsetFrames),
                                      after.sourceLengthFrames);
                    break;
                case Drag::trimOut:
                    after.sourceLengthFrames =
                        juce::jlimit (std::int64_t { 1 },
                                      std::max<std::int64_t> (1, cardFeed.sourceFramesTotal - after.sourceOffsetFrames),
                                      frame - after.sourceOffsetFrames);
                    break;
                case Drag::fadeIn:
                    after.fadeInFrames =
                        juce::jlimit (std::int64_t { 0 }, gc::core::kMaxRegionFadeFrames, frame);
                    break;
                case Drag::fadeOut:
                    after.fadeOutFrames =
                        juce::jlimit (std::int64_t { 0 }, gc::core::kMaxRegionFadeFrames,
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
            return juce::jlimit (std::int64_t { 0 }, total,
                                 (std::int64_t) ((double) (x - strip.getX())
                                                 / (double) std::max (1, strip.getWidth()) * (double) total));
        }

        void commitLength (int lengthBars)
        {
            auto after = cardFeed.region;
            after.lengthBars = juce::jlimit (gc::core::kMinRegionLengthBars,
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
            after.name = nameField.getText();
            listener.arrangeRegionEdit (cardFeed.region, after);
        }

        CardListener& listener;
        Feed cardFeed {};
        juce::TextEditor nameField;
        Drag dragging = Drag::none;
        gc::core::project::AudioRegion dragBefore {};
        std::int64_t dragFrame = 0;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (RegionCard)
    };

    //==========================================================================
    // Story 16 (CAP-13/AD-16): the EXPORT CARD (ui-framework §1 — export is a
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
            juce::String message;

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

            const auto chip = [&] (juce::Rectangle<int> rect, const juce::String& text, bool active,
                                   juce::uint32 activeColour)
            {
                g.setColour (juce::Colour (active ? activeColour : Pad::buttonIdle));
                g.fillRect (rect);
                g.setColour (juce::Colour (Pad::text));
                g.setFont (juce::Font (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(), 12.0f,
                                                          juce::Font::plain)));
                g.drawText (text, rect, juce::Justification::centred);
            };
            const auto label = [&] (juce::Rectangle<int> rect, const juce::String& text)
            {
                g.setColour (juce::Colour (Pad::detailText));
                g.setFont (12.0f);
                g.drawText (text, rect, juce::Justification::centredLeft);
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
                g.drawText ("CLOSE", closeCell(), juce::Justification::centred);
            }

            // The status line: the live progress while busy, the result or
            // refusal when done, the one-line explanation otherwise (mono
            // numbers, §3).
            auto message = messageRow();
            g.setFont (juce::Font (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(), 11.0f,
                                                      juce::Font::plain)));
            g.setColour (juce::Colour (state.busy ? Pad::rtTeal
                                                  : state.done ? Pad::tierActive : Pad::detailText));
            juce::String text = state.message;
            if (state.busy)
            {
                const int percent = state.framesTotal > 0
                                        ? (int) ((state.framesDone * 100) / state.framesTotal)
                                        : 0;
                text = "RENDERING " + juce::String (percent) + " % · "
                       + juce::String ((juce::int64) state.framesDone) + " / "
                       + juce::String ((juce::int64) state.framesTotal) + " frames";
            }
            else if (state.done && text.isEmpty())
                text = "wrote " + juce::String (state.filesWritten) + " file(s) · "
                       + juce::String ((juce::int64) state.framesTotal) + " frames";
            else if (text.isEmpty())
                text = "bar 0 to the arrangement's end + tail · mix or stems · "
                       + juce::String (state.bitDepth) + "-bit · " + juce::String (state.sampleRateHz) + " Hz";
            g.drawText (text, message, juce::Justification::centredLeft, true);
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
        , exportForward (*this)
        , exportCardPanel (exportForward)
    {
        setOpaque (true);
        setWantsKeyboardFocus (false);
        addAndMakeVisible (regionCard);
        regionCard.setVisible (false);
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
                repaint();
            }
            return;
        }
        feed = newFeed;
        // The card follows its region's doc mirror while open (the command
        // record moves it; an unchanged feed repaints nothing).
        refreshRegionCard();
        refreshExportCard();
        resized();
        repaint();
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

        int trackCount = 0;
        int width = 0;
        int height = 0;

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
            return { nameW, headerH, juce::jmax (1, width - nameW), rulerH };
        }
        // The visible lanes (vertical scroll is the pane host's; the geometry
        // lays out all 8 and the parent clips).
        [[nodiscard]] int laneCount() const { return trackCount; }
        [[nodiscard]] juce::Rectangle<int> lane (int index) const
        {
            return { 0, headerH + rulerH + index * laneH, width, laneH };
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
            return { nameW, headerH + rulerH + index * laneH,
                     juce::jmax (1, width - nameW), laneH };
        }
        // One bar's x span inside the lane body (all kMaxArrangementBars fit —
        // no horizontal scroll, §5).
        [[nodiscard]] int barWidth() const { return juce::jmax (1, (width - nameW) / gc::core::kMaxArrangementBars); }
        [[nodiscard]] int barToX (int bar) const { return nameW + bar * barWidth(); }
        [[nodiscard]] int xToBar (int x) const
        {
            return juce::jlimit (0, gc::core::kMaxArrangementBars - 1, (x - nameW) / barWidth());
        }
        [[nodiscard]] juce::Rectangle<int> spanRect (int trackIndex, int startBar, int endBar) const
        {
            return { barToX (startBar), lane (trackIndex).getY() + 2,
                     juce::jmax (1, (endBar - startBar) * barWidth()), laneH - 4 };
        }
        [[nodiscard]] juce::Rectangle<int> regionRect (int trackIndex, int startBar, int lengthBars) const
        {
            return { barToX (startBar), lane (trackIndex).getY() + 2,
                     juce::jmax (1, lengthBars * barWidth()), laneH - 4 };
        }
        // The region card overlays the lane area's bottom (the editor-card
        // precedent; it never scrolls horizontally).
        [[nodiscard]] juce::Rectangle<int> cardRect() const
        {
            constexpr int cardH = 3 * cardRowH + cardWaveH + 48 + cardRowH;
            return { 8, juce::jmax (8, height - cardH - 8), juce::jmax (280, width - 16), cardH };
        }
        // Story 16: the Export card overlays the same lane area (5 rows).
        [[nodiscard]] juce::Rectangle<int> exportCardRect() const
        {
            constexpr int cardH = 5 * ExportCard::rowH;
            return { 8, juce::jmax (8, height - cardH - 8), juce::jmax (320, width - 16), cardH };
        }
    };

    [[nodiscard]] Geometry geometry() const
    {
        Geometry g;
        g.trackCount = (int) feed.trackIds.size();
        g.width = getWidth();
        g.height = getHeight();
        return g;
    }

    // The span/region the gestures currently target (the tests' readout;
    // null = none).
    [[nodiscard]] const gc::core::project::ArrangementSpan* draggedSpan() const { return dragActive ? &dragSpan : nullptr; }
    [[nodiscard]] const gc::core::project::AudioRegion* draggedRegion() const { return regionDragActive ? &dragRegion : nullptr; }
    // The card child (the headless tests drive its gestures by position).
    [[nodiscard]] RegionCard& card() noexcept { return regionCard; }
    // Story 16: the Export card child + its open state (the tests drive it).
    [[nodiscard]] ExportCard& exportCard() noexcept { return exportCardPanel; }
    [[nodiscard]] bool exportOpen() const noexcept { return exportOpen_; }

    //==========================================================================
    // juce::Component
    //==========================================================================
    void paint (juce::Graphics& g) override;
    void resized() override
    {
        regionCard.setBounds (geometry().cardRect());
        exportCardPanel.setBounds (geometry().exportCardRect());
        exportCardPanel.setVisible (exportOpen_);
        repaint();
    }

    void mouseDown (const juce::MouseEvent& event) override
    {
        const auto position = event.position.toInt();
        const auto g = geometry();

        // Story 16: the Export card's header toggle (a UI-transient open/close).
        if (g.exportToggle().contains (position))
        {
            exportOpen_ = ! exportOpen_;
            exportCardPanel.setVisible (exportOpen_);
            repaint();
            return;
        }

        // The card overlays the pane: its own mouse handling runs first (the
        // child's events do not reach the pane).
        if (regionCard.isVisible() && g.cardRect().contains (position))
            return;

        // The arrangement-play toggle (an explicit target state — the shell
        // derives the target from the FED state (the commanded overlay's one
        // home, AD-24)).
        if (g.playToggle().contains (position))
        {
            listener.arrangePlaySet (! feed.arrange.arrangementPlay);
            return;
        }

        const int laneIndex = laneAt (position);
        if (laneIndex < 0)
            return;

        // Story 15: the REGIONS first. The selected region's remove zone,
        // then the move bodies (later regions hit first).
        for (int i = (int) feed.regionRecords.size() - 1; i >= 0; --i)
        {
            const auto& region = feed.regionRecords[(std::size_t) i];
            if (trackIndexOfRegion (region) != laneIndex)
                continue;
            auto rect = g.regionRect (laneIndex, region.startBar, region.lengthBars);
            if (region.id == feed.selectedRegionId)
            {
                if (rect.removeFromLeft (Geometry::removeZonePx).contains (position))
                {
                    listener.arrangeRegionRemove (region);
                    return;
                }
            }
            if (rect.contains (position))
            {
                regionDragActive = true;
                dragRegion = region;
                dragRegionAnchorBar = g.xToBar (position.x) - region.startBar;
                dragRegionPreviewBar = region.startBar;
                dragRegionMoved = false;
                repaint();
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
            auto rect = g.spanRect (spanTrack, span.startBar, span.endBar);
            if (span.clipId == feed.selectedClipId)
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
            if (rect.contains (position))
            {
                dragActive = true;
                dragSpan = span;
                dragMode = DragMode::move;
                dragAnchorBar = g.xToBar (position.x) - span.startBar;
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
        dragSpan.endBar = juce::jmin (gc::core::kMaxArrangementBars, startBar + lengthBars);
        dragMode = DragMode::place;
        dragAnchorBar = 0;
        repaint();
    }

    void mouseDrag (const juce::MouseEvent& event) override
    {
        if (regionDragActive)
        {
            const auto g = geometry();
            const int newStart = juce::jlimit (0, gc::core::kMaxArrangementBars - (int) dragRegion.lengthBars,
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
            const int newStart = juce::jlimit (0, gc::core::kMaxArrangementBars - 1, g.xToBar (event.position.toInt().x) - dragAnchorBar);
            const int spanLength = dragSpan.endBar - dragSpan.startBar;
            dragPreviewStart = newStart;
            dragPreviewEnd = juce::jmin (gc::core::kMaxArrangementBars, newStart + spanLength);
        }
        else if (dragMode == DragMode::resize)
        {
            const int newEnd = juce::jlimit (dragSpan.startBar + 1, gc::core::kMaxArrangementBars, g.xToBar (event.position.toInt().x) + 1);
            dragPreviewEnd = newEnd;
        }
        else if (dragMode == DragMode::place)
        {
            // The place's span follows the tap position (the end is the
            // selected clip's length).
            const int startBar = g.xToBar (event.position.toInt().x);
            const int lengthBars = juce::jmax (1, dragSpan.endBar - dragSpan.startBar);
            dragPreviewStart = startBar;
            dragPreviewEnd = juce::jmin (gc::core::kMaxArrangementBars, startBar + lengthBars);
        }
        repaint();
    }

    void mouseUp (const juce::MouseEvent& event) override
    {
        if (regionDragActive)
        {
            regionDragActive = false;
            const bool tapped = ! dragRegionMoved && event.getDistanceFromDragStart() <= 2;
            if (tapped)
            {
                // The tap: selection + the card opens (D7).
                listener.arrangeRegionSelected (dragRegion.id);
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
        dragActive = false;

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
            const int lengthBars = juce::jmax (1, endBar - startBar);
            listener.arrangeSpanPlace (dragSpan.clipId, finalStart,
                                       juce::jmin (gc::core::kMaxArrangementBars, finalStart + lengthBars));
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
        for (int i = 0; i < g.laneCount(); ++i)
            if (g.lane (i).contains (position))
                return i;
        return -1;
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
                return juce::jmax (1, (int) feed.clipLengths[i]);
        return 1;
    }

    [[nodiscard]] juce::String clipName (std::int64_t clipId) const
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
    gc::core::project::AudioRegion dragRegion {};
    int dragRegionAnchorBar = 0;
    int dragRegionPreviewBar = 0;
    bool dragRegionMoved = false;

    [[nodiscard]] std::int64_t dragLaneTrackId() const;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ArrangeTimeline)
};
} // namespace gc::ui

#include "ui/SampleEditor.h"

#include <cmath>

namespace gc::ui
{
using Pad = PadUiColours;

//==============================================================================
// Painting: the entry's title (name + mono meta), the peaks waveform with the
// in/out handles, the mono frame readout, the five buttons (TRIM / NORM /
// BACK / AUD / ASSIGN), the compact assign chooser when open, and the
// refusal line (the visible reason — never silent).
//==============================================================================
void SampleEditor::paint (juce::Graphics& g)
{
    g.fillAll (juce::Colour (Pad::paneBackground));

    // Title: the entry's name; the mono meta line (rate/channels/duration —
    // §2's mono-data rule).
    g.setColour (juce::Colour (Pad::text));
    g.setFont (16.0f);
    g.drawText (entry.name, titleBounds().removeFromLeft (titleBounds().getWidth() * 2 / 3),
                juce::Justification::centredLeft);

    g.setFont (juce::Font (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(), 12.0f, juce::Font::plain)));
    g.setColour (juce::Colour (Pad::detailText));
    g.drawText (juce::String::formatted ("%dch %gHz %ds", entry.channels, (double) entry.sampleRate,
                                         entry.lengthSamples > 0 && entry.sampleRate > 0
                                             ? (double) entry.lengthSamples / (double) entry.sampleRate : 0.0),
                titleBounds().removeFromRight (titleBounds().getWidth() / 3),
                juce::Justification::centredRight);

    // The waveform: one min/max column per pixel from the visible window's
    // buckets (story 37 D37-b/D37-c); the trimmed-out regions veil. The
    // play/selection accent is the §2 amber on the handles (the RT teal is
    // reserved for RT telemetry — §2).
    const auto wave = waveBounds();
    g.setColour (juce::Colour (Pad::rowStripe));
    g.fillRect (wave);
    if (! entry.peaks.empty() && wave.getWidth() > 0)
    {
        const int buckets = (int) entry.peaks.size();
        const double total = (double) entry.lengthSamples;
        const bool zoomed = zoomSpan > 0.0 && total > 0.0;
        const double span = zoomed ? zoomSpan : total;
        const double first = zoomed ? zoomFirst : 0.0;
        const float midY = (float) wave.getCentreY();
        const float halfH = (float) wave.getHeight() * 0.5f - 1.0f;
        for (int px = 0; px < wave.getWidth(); ++px)
        {
            const double f0 = span > 0.0 ? first + (double) px / (double) wave.getWidth() * span : 0.0;
            const double f1 = span > 0.0 ? first + (double) (px + 1) / (double) wave.getWidth() * span : 0.0;
            int b0 = 0;
            int b1 = buckets - 1;
            if (total > 0.0)
            {
                b0 = juce::jlimit (0, buckets - 1, (int) (f0 / total * (double) buckets));
                b1 = juce::jlimit (0, buckets - 1, (int) ((f1 - 1e-9) / total * (double) buckets));
            }
            if (b1 < b0)
                b1 = b0;
            float lo = 1.0f;
            float hi = -1.0f;
            for (int b = b0; b <= b1; ++b)
            {
                lo = juce::jmin (lo, entry.peaks[(std::size_t) b].minV);
                hi = juce::jmax (hi, entry.peaks[(std::size_t) b].maxV);
            }
            if (lo > hi)
                lo = hi = 0.0f;
            const double centreFrame = span > 0.0
                                           ? first + ((double) px + 0.5) / (double) wave.getWidth() * span
                                           : 0.0;
            const bool outside = centreFrame < (double) inFrame || centreFrame >= (double) outFrame;
            auto top = midY - hi * halfH;
            auto bottom = midY - lo * halfH;
            g.setColour (juce::Colour (outside ? Pad::buttonIdle : Pad::detailText));
            g.fillRect (juce::Rectangle<float> ((float) (wave.getX() + px), top, 1.0f,
                                                juce::jmax (1.0f, bottom - top)));
        }
        // The in/out handles (the §2 amber; the dragged one brightens). A
        // handle scrolled out of the visible window is not drawn.
        const auto paintHandle = [&] (std::int64_t frame, bool dragged)
        {
            const int x = xAtFrame (frame);
            if (x < wave.getX() || x > wave.getRight())
                return;
            g.setColour (juce::Colour (dragged ? Pad::tierActive : Pad::padSelected));
            g.fillRect (x - 1, wave.getY(), 3, wave.getHeight());
        };
        paintHandle (inFrame, dragging == Drag::in);
        paintHandle (outFrame, dragging == Drag::out);
    }

    // The mono frame readout (the in/out numbers — §2's mono-data rule).
    g.setFont (juce::Font (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(), 13.0f, juce::Font::plain)));
    g.setColour (juce::Colour (inFrame >= outFrame && entry.lengthSamples > 0 ? Pad::dangerRefusal : Pad::text));
    g.drawText (juce::String::formatted ("in %lld  out %lld  of %lld frames",
                                         (long long) inFrame, (long long) outFrame, (long long) entry.lengthSamples),
                infoBounds(), juce::Justification::centredLeft);

    // The buttons.
    const auto paintButton = [&] (const juce::Rectangle<int>& cell, const char* label, juce::uint32 fill)
    {
        g.setColour (juce::Colour (fill));
        g.fillRect (cell);
        g.setColour (juce::Colour (Pad::text));
        g.setFont (13.0f);
        g.drawText (label, cell, juce::Justification::centred);
    };
    const bool fullRange = inFrame == 0 && outFrame == entry.lengthSamples;
    const bool inverted = inFrame >= outFrame && entry.lengthSamples > 0;
    paintButton (trimCell(), "TRIM", (! fullRange && ! inverted) ? Pad::tierActive : Pad::buttonIdle);
    paintButton (normCell(), "NORMALISE", Pad::buttonIdle);
    paintButton (backCell(), "BACK", Pad::buttonIdle);
    paintButton (auditionCell(), auditioning ? "STOP" : "TRIG", auditioning ? Pad::tierActive : Pad::buttonIdle);
    paintButton (assignToggleCell(), "ASSIGN", showChooser ? Pad::buttonActive : Pad::buttonIdle);

    // The compact assign chooser (the INVERSE of AssignPane: pad target).
    if (showChooser)
    {
        // Story 15 (D9): the TRACK targets (the 8 doc tracks) — the CAP-3
        // ledger leg's assign-to-track targets.
        for (int index = 0; index < (int) chooserTrackIds.size(); ++index)
        {
            const auto cell = chooserTrackCell (index);
            g.setColour (juce::Colour (Pad::buttonIdle));
            g.fillRect (cell);
            g.setColour (juce::Colour (Pad::text));
            g.setFont (12.0f);
            g.drawText (chooserTrackNames[index], cell.reduced (4, 0), juce::Justification::centred, 1);
        }
        for (int bank = 0; bank < gc::core::kPadBanks; ++bank)
        {
            const auto cell = chooserBankCell (bank);
            g.setColour (juce::Colour (bank == chooserBank ? Pad::tierActive : Pad::buttonIdle));
            g.fillRect (cell);
            g.setColour (juce::Colour (Pad::text));
            g.setFont (12.0f);
            g.drawText (juce::String (bank), cell, juce::Justification::centred);
        }
        for (int pad = 0; pad < gc::core::kPadsPerBank; ++pad)
        {
            const auto cell = chooserPadCell (chooserBank, pad);
            g.setColour (juce::Colour (Pad::buttonIdle));
            g.fillRect (cell);
            g.setColour (juce::Colour (Pad::text));
            g.setFont (13.0f);
            g.drawText (juce::String (pad), cell, juce::Justification::centred);
        }
    }

    // The refusal line (the visible reason; the §2 danger token).
    if (refusal.isNotEmpty())
    {
        g.setColour (juce::Colour (Pad::dangerRefusal));
        g.setFont (12.0f);
        g.drawText (refusal, getLocalBounds().removeFromBottom (18).reduced (8, 0), juce::Justification::centredLeft);
    }
}

//==============================================================================
// Story 37 (D37-b): the visible window's mapping and the pinch/pan zoom.
// =============================================================================
SampleEditor::Zoom SampleEditor::zoom() const
{
    const int width = waveBounds().getWidth();
    const double total = (double) entry.lengthSamples;
    const bool zoomed = zoomSpan > 0.0;
    const double span = zoomed ? zoomSpan : total;
    const double first = zoomed ? zoomFirst : 0.0;
    return { first, width > 0 ? span / (double) width : 0.0 };
}

double SampleEditor::minVisibleSpan() const
{
    const int width = waveBounds().getWidth();
    double span = (double) width / kEditorMaxZoomPxPerFrame;
    span = juce::jmax (1.0, span);
    return juce::jmin (span, (double) juce::jmax<std::int64_t> (1, entry.lengthSamples));
}

std::int64_t SampleEditor::frameAtX (int x) const
{
    const auto wave = waveBounds();
    if (wave.getWidth() <= 0 || entry.lengthSamples <= 0)
        return 0;
    const bool zoomed = zoomSpan > 0.0;
    const double span = zoomed ? zoomSpan : (double) entry.lengthSamples;
    const double first = zoomed ? zoomFirst : 0.0;
    const double ratio = juce::jlimit (0.0, 1.0, (double) (x - wave.getX()) / (double) wave.getWidth());
    return (std::int64_t) (first + ratio * span + 0.5);
}

int SampleEditor::xAtFrame (std::int64_t frame) const
{
    const auto wave = waveBounds();
    if (entry.lengthSamples <= 0)
        return wave.getX();
    const bool zoomed = zoomSpan > 0.0;
    const double span = zoomed ? zoomSpan : (double) entry.lengthSamples;
    const double first = zoomed ? zoomFirst : 0.0;
    if (span <= 0.0)
        return wave.getX();
    return wave.getX() + (int) (((double) frame - first) * (double) wave.getWidth() / span);
}

void SampleEditor::mouseMagnify (const juce::MouseEvent& event, float scaleFactor)
{
    if (! std::isfinite (scaleFactor) || scaleFactor <= 0.0f)
        return;
    if (dragging == Drag::in || dragging == Drag::out)
        return;
    const auto wave = waveBounds();
    if (wave.getWidth() <= 0 || entry.lengthSamples <= 0)
        return;
    bodyTapPending = false;
    dragging = Drag::none;
    const double total = (double) entry.lengthSamples;
    const double oldSpan = zoomSpan > 0.0 ? zoomSpan : total;
    const double oldFirst = zoomSpan > 0.0 ? zoomFirst : 0.0;
    const double focalX = juce::jlimit ((double) wave.getX(), (double) wave.getRight(),
                                        (double) event.position.getX());
    const double v = (focalX - (double) wave.getX()) / (double) wave.getWidth();
    const double focalFrame = oldFirst + v * oldSpan;
    const double newSpan = juce::jlimit (minVisibleSpan(), total, oldSpan / (double) scaleFactor);
    if (newSpan >= total - 1e-9)
    {
        // Pinch-out returns to fit and never zooms out past it.
        if (zoomSpan != 0.0 || zoomFirst != 0.0)
        {
            zoomSpan = 0.0;
            zoomFirst = 0.0;
            repaint();
        }
        return;
    }
    double newFirst = focalFrame - v * newSpan;
    newFirst = juce::jlimit (0.0, juce::jmax (0.0, total - newSpan), newFirst);
    if (newSpan == zoomSpan && newFirst == zoomFirst)
        return;
    zoomSpan = newSpan;
    zoomFirst = newFirst;
    repaint();
}

//==============================================================================
// Gestures: a wave tap grabs the NEAREST handle (touch-friendly — no small
// grab zones), a handle drag previews locally, a body drag pans the zoomed
// view (with a slop so a tap never pans), and the TRIM tap commits exactly
// once. The chooser's bank/pad taps commit one assign request each.
//==============================================================================
void SampleEditor::mouseDown (const juce::MouseEvent& event)
{
    const auto position = event.position.toInt();
    refusal.clear();

    // The chooser first (it overlays the pane's lower area when open).
    if (showChooser)
    {
        // Story 15 (D9): a track tap is ONE assign request (a region at the
        // playhead's bar).
        for (int index = 0; index < (int) chooserTrackIds.size(); ++index)
            if (chooserTrackCell (index).contains (position))
            {
                listener.editorAssignTrackChosen (chooserTrackIds[(std::size_t) index]);
                return;
            }
        for (int bank = 0; bank < gc::core::kPadBanks; ++bank)
            if (chooserBankCell (bank).contains (position))
            {
                chooserBank = bank;   // UI-transient selection
                repaint();
                return;
            }
        for (int pad = 0; pad < gc::core::kPadsPerBank; ++pad)
            if (chooserPadCell (chooserBank, pad).contains (position))
            {
                listener.editorAssignChosen (chooserBank, pad);   // ONE assign request per pad tap
                return;
            }
    }

    // The button row.
    if (trimCell().contains (position))
    {
        const bool fullRange = inFrame == 0 && outFrame == entry.lengthSamples;
        if (fullRange)
        {
            refusal = "nothing to trim: the range covers the whole take";
            repaint();
            return;   // unchanged commits nothing
        }
        if (inFrame >= outFrame && entry.lengthSamples > 0)
        {
            refusal = juce::String::formatted ("refused: in (%lld) >= out (%lld) - the range must satisfy 0 <= in < out",
                                               (long long) inFrame, (long long) outFrame);
            repaint();
            return;   // inverted range refused naming the bounds
        }
        listener.editorTrimRequested (inFrame, outFrame);   // commit-once: exactly ONE request per tap
        return;
    }
    if (normCell().contains (position))
    {
        listener.editorNormaliseRequested();
        return;
    }
    if (backCell().contains (position))
    {
        listener.editorBackRequested();
        return;
    }
    if (auditionCell().contains (position))
    {
        auditioning = ! auditioning;   // the loopback-1 overlay: the tap derives from what this editor commanded
        listener.editorAuditionSet (auditioning);
        repaint();
        return;
    }
    if (assignToggleCell().contains (position))
    {
        showChooser = ! showChooser;
        repaint();
        return;
    }

    // The wave: a tap grabs the NEAREST handle (touch-friendly — no small
    // grab zones), a drag near a handle moves it, and a body drag pans the
    // zoomed view after the 3 px slop (story 37 D37-b).
    const auto wave = waveBounds();
    if (wave.contains (position) && entry.lengthSamples > 0)
    {
        const int inX = xAtFrame (inFrame);
        const int outX = xAtFrame (outFrame);
        const int dIn = std::abs (position.x - inX);
        const int dOut = std::abs (position.x - outX);
        if (juce::jmin (dIn, dOut) <= kHandleGrabPx)
        {
            dragging = dIn <= dOut ? Drag::in : Drag::out;
            const std::int64_t frame = frameAtX (position.x);
            if (dragging == Drag::in)
                inFrame = juce::jlimit (std::int64_t { 0 }, entry.lengthSamples, frame);
            else
                outFrame = juce::jlimit (std::int64_t { 0 }, entry.lengthSamples, frame);
            repaint();
        }
        else
        {
            dragging = Drag::pan;
            panDownX = position.x;
            panLastX = position.x;
            panStarted = false;
            bodyTapPending = true;
        }
    }
}

void SampleEditor::mouseDrag (const juce::MouseEvent& event)
{
    if (dragging == Drag::none)
        return;
    if (dragging == Drag::pan)
    {
        const int x = event.position.toInt().x;
        if (! panStarted)
        {
            if (std::abs (x - panDownX) <= kPanSlopPx)
                return;   // a tap never pans
            panStarted = true;
            panLastX = panDownX;
            bodyTapPending = false;
        }
        const int dx = x - panLastX;
        panLastX = x;
        if (dx == 0 || zoomSpan <= 0.0 || entry.lengthSamples <= 0)
            return;
        const int width = waveBounds().getWidth();
        if (width <= 0)
            return;
        const double framesPerPx = zoomSpan / (double) width;
        const double maxFirst = juce::jmax (0.0, (double) entry.lengthSamples - zoomSpan);
        zoomFirst = juce::jlimit (0.0, maxFirst, zoomFirst - (double) dx * framesPerPx);
        repaint();
        return;
    }
    const std::int64_t frame = frameAtX (event.position.toInt().x);
    if (dragging == Drag::in)
        inFrame = juce::jlimit (std::int64_t { 0 }, entry.lengthSamples, frame);
    else
        outFrame = juce::jlimit (std::int64_t { 0 }, entry.lengthSamples, frame);
    repaint();
}

void SampleEditor::mouseUp (const juce::MouseEvent&)
{
    // A body tap (below the pan slop) grabs the nearest handle: the tap
    // previews only; TRIM stays the one commit.
    if (dragging == Drag::pan && ! panStarted && bodyTapPending && entry.lengthSamples > 0)
    {
        const auto wave = waveBounds();
        const int x = juce::jlimit (wave.getX() - 1, wave.getRight(), panDownX);
        const std::int64_t frame = frameAtX (x);
        const int inX = xAtFrame (inFrame);
        const int outX = xAtFrame (outFrame);
        if (std::abs (x - inX) <= std::abs (x - outX))
            inFrame = juce::jlimit (std::int64_t { 0 }, entry.lengthSamples, frame);
        else
            outFrame = juce::jlimit (std::int64_t { 0 }, entry.lengthSamples, frame);
    }
    dragging = Drag::none;   // the preview ends; the TRIM tap is the only commit
    panStarted = false;
    bodyTapPending = false;
    repaint();
}
} // namespace gc::ui

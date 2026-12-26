#include "ui/SampleEditor.h"

#include <cmath>
#include "base/String.h"
#include "base/Math.h"
#include "ToolkitTextBridge.h"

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
    g.drawText (toolkitText (entry.name), titleBounds().removeFromLeft (titleBounds().getWidth() * 2 / 3),
                juce::Justification::centredLeft);

    g.setFont (juce::Font (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(), 12.0f, juce::Font::plain)));
    g.setColour (juce::Colour (Pad::detailText));
    // Story 37 follow-up (cover hands-check): the duration was passed to %ds as
    // a double (format mismatch - the readout showed garbage like
    // "-224799036s"). Format it as seconds with two decimals and shrink-to-fit
    // so the duration survives at the 355 px cover width.
    g.drawFittedText (toolkitText (metaText (entry.channels, entry.sampleRate, entry.lengthSamples)),
                      titleBounds().removeFromRight (titleBounds().getWidth() / 3),
                      juce::Justification::centredRight, 1, 0.65f);

    // The waveform: one min/max column per pixel from the visible window's
    // buckets (story 37 D37-b/D37-c); the trimmed-out regions veil. The
    // play/selection accent is the §2 amber on the handles (the RT teal is
    // reserved for RT telemetry — §2).
    const auto wave = waveBounds();
    g.setColour (juce::Colour (Pad::rowStripe));
    g.fillRect (wave);
    if (! entry.peaks.empty() && wave.getWidth() > 0 && entry.lengthSamples > 0)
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
                b0 = gc::clamp (0, buckets - 1, (int) (f0 / total * (double) buckets));
                b1 = gc::clamp (0, buckets - 1, (int) ((f1 - 1e-9) / total * (double) buckets));
            }
            if (b1 < b0)
                b1 = b0;
            float lo = 1.0f;
            float hi = -1.0f;
            for (int b = b0; b <= b1; ++b)
            {
                lo = gc::minOf (lo, entry.peaks[(std::size_t) b].minV);
                hi = gc::maxOf (hi, entry.peaks[(std::size_t) b].maxV);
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
                                                gc::maxOf (1.0f, bottom - top)));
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

    // The mono readout (story 37 D37-d): IN/OUT as time and frames, LEN as
    // time between them — §2's mono-data rule.
    g.setFont (juce::Font (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(), 12.0f, juce::Font::plain)));
    g.setColour (juce::Colour (inFrame >= outFrame && entry.lengthSamples > 0 ? Pad::dangerRefusal : Pad::text));
    g.drawFittedText (toolkitText (infoLineText()), infoBounds(), juce::Justification::centredLeft, 1, 0.6f);

    // Story 37 (D37-d): the four trim steppers in their own 44 px row.
    const auto paintStepper = [&] (const juce::Rectangle<int>& cell, const char* label)
    {
        g.setColour (juce::Colour (Pad::buttonIdle));
        g.fillRect (cell);
        g.setColour (juce::Colour (Pad::text));
        g.setFont (13.0f);
        g.drawFittedText (toolkitText (label), cell, juce::Justification::centred, 1, 0.7f);
    };
    paintStepper (inMinusCell(), "IN -");
    paintStepper (inPlusCell(), "IN +");
    paintStepper (outMinusCell(), "OUT -");
    paintStepper (outPlusCell(), "OUT +");

    // The buttons.
    const auto paintButton = [&] (const juce::Rectangle<int>& cell, const char* label, std::uint32_t fill)
    {
        g.setColour (juce::Colour (fill));
        g.fillRect (cell);
        g.setColour (juce::Colour (Pad::text));
        g.setFont (13.0f);
        g.drawText (toolkitText (label), cell, juce::Justification::centred);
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
        g.setColour (juce::Colour (Pad::paneBackground));
        g.fillRect (chooserBounds());
        // Story 15 (D9): the TRACK targets (the 8 doc tracks) — the CAP-3
        // ledger leg's assign-to-track targets.
        for (int index = 0; index < (int) chooserTrackIds.size(); ++index)
        {
            const auto cell = chooserTrackCell (index);
            g.setColour (juce::Colour (Pad::buttonIdle));
            g.fillRect (cell);
            g.setColour (juce::Colour (Pad::text));
            g.setFont (12.0f);
            g.drawText (toolkitText (chooserTrackNames[index]), cell.reduced (4, 0), juce::Justification::centred, 1);
        }
        for (int bank = 0; bank < gc::core::kPadBanks; ++bank)
        {
            const auto cell = chooserBankCell (bank);
            g.setColour (juce::Colour (bank == chooserBank ? Pad::tierActive : Pad::buttonIdle));
            g.fillRect (cell);
            g.setColour (juce::Colour (Pad::text));
            g.setFont (12.0f);
            g.drawText (toolkitText (gc::String (bank)), cell, juce::Justification::centred);
        }
        for (int pad = 0; pad < gc::core::kPadsPerBank; ++pad)
        {
            const auto cell = chooserPadCell (chooserBank, pad);
            g.setColour (juce::Colour (Pad::buttonIdle));
            g.fillRect (cell);
            g.setColour (juce::Colour (Pad::text));
            g.setFont (13.0f);
            g.drawText (toolkitText (gc::String (pad)), cell, juce::Justification::centred);
        }
    }

    // The refusal line (the visible reason; the §2 danger token).
    if (refusal.isNotEmpty())
    {
        g.setColour (juce::Colour (Pad::dangerRefusal));
        g.setFont (12.0f);
        g.drawText (toolkitText (refusal), getLocalBounds().removeFromBottom (18).reduced (8, 0), juce::Justification::centredLeft);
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
    span = gc::maxOf (1.0, span);
    return gc::minOf (span, (double) gc::maxOf<std::int64_t> (1, entry.lengthSamples));
}

//==============================================================================
// Story 37 (D37-d): the readout formatting and the 10 ms trim step.
//==============================================================================
gc::String SampleEditor::formatFrames (std::int64_t frames, int sampleRate)
{
    if (sampleRate <= 0 || frames <= 0)
        return "00:00.000";
    const std::int64_t totalMs = (frames * 1000 + (std::int64_t) sampleRate / 2) / (std::int64_t) sampleRate;
    const std::int64_t minutes = totalMs / 60000;
    const std::int64_t seconds = (totalMs / 1000) % 60;
    const std::int64_t millis = totalMs % 1000;
    return gc::String::formatted ("%02lld:%02lld.%03lld", (long long) minutes, (long long) seconds,
                                    (long long) millis);
}

gc::String SampleEditor::infoLineText() const
{
    const std::int64_t lengthFrames = gc::maxOf<std::int64_t> (0, outFrame - inFrame);
    return "IN " + formatFrames (inFrame, entry.sampleRate)
           + " (" + gc::String ((std::int64_t) inFrame) + ")"
           + "  OUT " + formatFrames (outFrame, entry.sampleRate)
           + " (" + gc::String ((std::int64_t) outFrame) + ")"
           + "  LEN " + formatFrames (lengthFrames, entry.sampleRate);
}

std::int64_t SampleEditor::stepFrames() const
{
    if (entry.sampleRate <= 0)
        return 0;
    return ((std::int64_t) entry.sampleRate * (std::int64_t) gc::core::kSampleEditorStepMs + 500) / 1000;
}

std::int64_t SampleEditor::frameAtX (int x) const
{
    const auto wave = waveBounds();
    if (wave.getWidth() <= 0 || entry.lengthSamples <= 0)
        return 0;
    const bool zoomed = zoomSpan > 0.0;
    const double span = zoomed ? zoomSpan : (double) entry.lengthSamples;
    const double first = zoomed ? zoomFirst : 0.0;
    const double ratio = gc::clamp (0.0, 1.0, (double) (x - wave.getX()) / (double) wave.getWidth());
    return (std::int64_t) (first + ratio * span + 0.5);
}

gc::String SampleEditor::metaText (int channels, int sampleRate, std::int64_t lengthSamples)
{
    const double durationSeconds = lengthSamples > 0 && sampleRate > 0
                                       ? (double) lengthSamples / (double) sampleRate : 0.0;
    return gc::String::formatted ("%dch %dHz %.2fs", channels, sampleRate, durationSeconds);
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

void SampleEditor::resized()
{
    // Story 37 QA: a resize (fold/unfold/window change) re-clamps the zoomed
    // window to the new width's minimum span and bounds, so the 8 px/frame
    // ceiling and the frame mapping stay valid.
    if (zoomSpan > 0.0 && entry.lengthSamples > 0)
    {
        zoomSpan = gc::clamp (minVisibleSpan(), (double) entry.lengthSamples, zoomSpan);
        zoomFirst = gc::clamp (0.0, gc::maxOf (0.0, (double) entry.lengthSamples - zoomSpan), zoomFirst);
    }
}

void SampleEditor::visibilityChanged()
{
    if (! isVisible())
    {
        pinchGuard.reset();
        cancelArmedPreview();
    }
}

void SampleEditor::applyStepperIndex (int index)
{
    const std::int64_t step = stepFrames();
    if (step <= 0 || entry.lengthSamples <= 0)
        return;
    switch (index)
    {
        case 0: inFrame = gc::clamp (std::int64_t { 0 }, outFrame, inFrame - step); break;
        case 1: inFrame = gc::clamp (std::int64_t { 0 }, outFrame, inFrame + step); break;
        case 2: outFrame = gc::clamp (inFrame, entry.lengthSamples, outFrame - step); break;
        case 3: outFrame = gc::clamp (inFrame, entry.lengthSamples, outFrame + step); break;
        default: break;
    }
    repaint();
}

void SampleEditor::mouseMagnify (const juce::MouseEvent& event, float scaleFactor)
{
    if (! std::isfinite (scaleFactor) || scaleFactor <= 0.0f)
        return;
    const auto wave = waveBounds();
    if (wave.getWidth() <= 0 || entry.lengthSamples <= 0 || showChooser)
        return;
    // 2026-12-25 (F166 hands-check): a pinch wins over an armed handle preview
    // or pan candidate (a handle drag previews only - TRIM is the one commit),
    // so the zoom applies even when the first finger landed near a handle.
    // Story 37 QA: the preview is RESTORED, not left shifted by the first finger.
    cancelArmedPreview();
    const double total = (double) entry.lengthSamples;
    const double oldSpan = zoomSpan > 0.0 ? zoomSpan : total;
    const double oldFirst = zoomSpan > 0.0 ? zoomFirst : 0.0;
    const double focalX = gc::clamp ((double) wave.getX(), (double) wave.getRight(),
                                        (double) event.position.getX());
    const double v = (focalX - (double) wave.getX()) / (double) wave.getWidth();
    const double focalFrame = oldFirst + v * oldSpan;
    const double newSpan = gc::clamp (minVisibleSpan(), total, oldSpan / (double) scaleFactor);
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
    newFirst = gc::clamp (0.0, gc::maxOf (0.0, total - newSpan), newFirst);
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
    // 2026-12-25 (F166 hands-check): a second finger starts a pinch - cancel
    // whatever the first finger armed (a pan candidate or a handle preview) and
    // ignore every pointer event until all fingers are up; mouseMagnify (the
    // shell's pinch bridge) owns the zoom.
    if (pinchGuard.pointerDown (event.source.getIndex()))
    {
        cancelArmedPreview();
        repaint();
        return;
    }
    pendingStepper = {};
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
        return;   // the open chooser is modal: a gap tap never reaches the controls behind it
    }

    // Story 37 (D37-d): the four trim steppers - they move a handle by 10 ms
    // (rounded to whole frames at the entry's stored rate) and never commit:
    // they never pass the other handle or the ends. TRIM stays the one commit.
    // QA: the move happens on RELEASE inside the same cell (a pinch or drag
    // starting on the cell never changes the handles).
    for (int index = 0; index < 4; ++index)
        if (stepperCell (index).contains (position))
        {
            pendingStepper = { true, index, event.position };
            return;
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
            refusal = gc::String::formatted ("refused: in (%lld) >= out (%lld) - the range must satisfy 0 <= in < out",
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
        if (gc::minOf (dIn, dOut) <= kHandleGrabPx)
        {
            dragging = dIn <= dOut ? Drag::in : Drag::out;
            handlePreviewIn = inFrame;
            handlePreviewOut = outFrame;
            handlePreviewActive = true;
            const std::int64_t frame = frameAtX (position.x);
            if (dragging == Drag::in)
                inFrame = gc::clamp (std::int64_t { 0 }, entry.lengthSamples, frame);
            else
                outFrame = gc::clamp (std::int64_t { 0 }, entry.lengthSamples, frame);
            repaint();
        }
        else
        {
            handlePreviewActive = false;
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
    if (pinchGuard.pointerDrag (event.source.getIndex()))
    {
        cancelArmedPreview();
        return;
    }
    if (pendingStepper.valid
        && event.position.getDistanceFrom (pendingStepper.start) > 10.0f)
        pendingStepper = {};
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
        const double maxFirst = gc::maxOf (0.0, (double) entry.lengthSamples - zoomSpan);
        zoomFirst = gc::clamp (0.0, maxFirst, zoomFirst - (double) dx * framesPerPx);
        repaint();
        return;
    }
    const std::int64_t frame = frameAtX (event.position.toInt().x);
    if (dragging == Drag::in)
        inFrame = gc::clamp (std::int64_t { 0 }, entry.lengthSamples, frame);
    else
        outFrame = gc::clamp (std::int64_t { 0 }, entry.lengthSamples, frame);
    repaint();
}

void SampleEditor::mouseUp (const juce::MouseEvent& event)
{
    if (pinchGuard.pointerUp (event.source.getIndex()))
    {
        cancelArmedPreview();
        repaint();
        return;
    }
    if (pendingStepper.valid)
    {
        const auto stepper = pendingStepper;
        pendingStepper = {};
        if (stepper.index >= 0 && stepperCell (stepper.index).contains (event.position.toInt())
            && event.position.getDistanceFrom (stepper.start) <= 10.0f)
            applyStepperIndex (stepper.index);
    }
    // A body tap (below the pan slop) grabs the nearest handle: the tap
    // previews only; TRIM stays the one commit.
    if (dragging == Drag::pan && ! panStarted && bodyTapPending && entry.lengthSamples > 0)
    {
        const auto wave = waveBounds();
        const int x = gc::clamp (wave.getX() - 1, wave.getRight(), panDownX);
        const std::int64_t frame = frameAtX (x);
        const int inX = xAtFrame (inFrame);
        const int outX = xAtFrame (outFrame);
        if (std::abs (x - inX) <= std::abs (x - outX))
            inFrame = gc::clamp (std::int64_t { 0 }, entry.lengthSamples, frame);
        else
            outFrame = gc::clamp (std::int64_t { 0 }, entry.lengthSamples, frame);
    }
    dragging = Drag::none;   // the preview ends; the TRIM tap is the only commit
    handlePreviewActive = false;
    panStarted = false;
    bodyTapPending = false;
    repaint();
}
} // namespace gc::ui

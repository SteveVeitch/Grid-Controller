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

    // The waveform: bucketed min/max bars; the trimmed-out regions veil. The
    // play/selection accent is the §2 amber on the handles (the RT teal is
    // reserved for RT telemetry — §2).
    const auto wave = waveBounds();
    g.setColour (juce::Colour (Pad::rowStripe));
    g.fillRect (wave);
    if (! entry.peaks.empty() && wave.getWidth() > 0)
    {
        const int buckets = (int) entry.peaks.size();
        const float barW = (float) wave.getWidth() / (float) buckets;
        const float midY = (float) wave.getCentreY();
        const float halfH = (float) wave.getHeight() * 0.5f - 1.0f;
        for (int i = 0; i < buckets; ++i)
        {
            const float frameRatio = (float) (std::int64_t) i / (float) buckets;
            const bool outside = (std::int64_t) (frameRatio * (double) entry.lengthSamples) < inFrame
                                 || frameRatio * (double) entry.lengthSamples >= (double) outFrame;
            const auto bar = juce::Rectangle<float> (wave.getX() + (float) i * barW, 0.0f, juce::jmax (1.0f, barW - 1.0f),
                                                     (float) wave.getHeight());
            const float lo = entry.peaks[(std::size_t) i].minV;
            const float hi = entry.peaks[(std::size_t) i].maxV;
            auto top = midY - hi * halfH;
            auto bottom = midY - lo * halfH;
            g.setColour (juce::Colour (outside ? Pad::buttonIdle : Pad::detailText));
            g.fillRect (bar.withTop (top).withBottom (bottom));
        }
        // The in/out handles (the §2 amber; the dragged one brightens).
        const auto paintHandle = [&] (std::int64_t frame, bool dragged)
        {
            const int x = xAtFrame (frame);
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

std::int64_t SampleEditor::frameAtX (int x) const
{
    const auto wave = waveBounds();
    if (wave.getWidth() <= 0 || entry.lengthSamples <= 0)
        return 0;
    const double ratio = (double) (x - wave.getX()) / (double) wave.getWidth();
    return (std::int64_t) (juce::jlimit (0.0, 1.0, ratio) * (double) entry.lengthSamples + 0.5);
}

int SampleEditor::xAtFrame (std::int64_t frame) const
{
    const auto wave = waveBounds();
    if (entry.lengthSamples <= 0)
        return wave.getX();
    return wave.getX() + (int) ((double) frame * (double) wave.getWidth() / (double) entry.lengthSamples);
}

//==============================================================================
// Gestures: a wave tap grabs the NEAREST handle (touch-friendly — no small
// grab zones), the drag previews locally, and the TRIM tap commits exactly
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

    // The wave: grab the NEAREST handle (touch-friendly — no small grab zones),
    // then the drag previews until release.
    const auto wave = waveBounds();
    if (wave.contains (position) && entry.lengthSamples > 0)
    {
        const std::int64_t frame = frameAtX (position.x);
        const int positionX = position.x;
        const int inX = xAtFrame (inFrame);
        const int outX = xAtFrame (outFrame);
        dragging = (std::abs (positionX - inX) <= std::abs (positionX - outX)) ? Drag::in : Drag::out;
        if (dragging == Drag::in)
            inFrame = juce::jlimit (std::int64_t { 0 }, entry.lengthSamples, frame);
        else
            outFrame = juce::jlimit (std::int64_t { 0 }, entry.lengthSamples, frame);
        repaint();
    }
}

void SampleEditor::mouseDrag (const juce::MouseEvent& event)
{
    if (dragging == Drag::none)
        return;
    const std::int64_t frame = frameAtX (event.position.toInt().x);
    if (dragging == Drag::in)
        inFrame = juce::jlimit (std::int64_t { 0 }, entry.lengthSamples, frame);
    else
        outFrame = juce::jlimit (std::int64_t { 0 }, entry.lengthSamples, frame);
    repaint();
}

void SampleEditor::mouseUp (const juce::MouseEvent&)
{
    dragging = Drag::none;   // the preview ends; the TRIM tap is the only commit
    repaint();
}
} // namespace gc::ui

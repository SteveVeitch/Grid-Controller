#include "ui/Sequencer.h"

namespace gc::ui
{
using Pad = PadUiColours;

//==============================================================================
// resizes(): the geometry is the one computed layout (the shared-geometry
// pattern: paint and hit-testing both read it, and the headless tests mirror
// it). resized() only — nothing restarts.
//==============================================================================
void Sequencer::resized()
{
    geometry = Geometry::compute (getWidth(), getHeight(), pattern.length);
}

//==============================================================================
// Painting (tokens only, ui-framework §2/§5): the bank row, the pattern
// settings row (length + swing + the honest story-10 placeholder), the 16-pad
// step grid with the per-step badges, the velocity lane, the step editor row
// and the playhead column (RT telemetry, the padPlaying token). Numbers render
// in the mono face; the amber Accent marks the selection.
//==============================================================================
void Sequencer::paint (juce::Graphics& g)
{
    g.fillAll (juce::Colour (Pad::paneBackground));

    // ---- the bank row (the pane's selected bank reaches all 8 banks) ----
    for (int b = 0; b < gc::core::kPadBanks; ++b)
    {
        const auto cell = geometry.bankCell (b);
        const bool active = b == bank;
        g.setColour (juce::Colour (active ? Pad::buttonActive : Pad::buttonIdle));
        g.fillRect (cell);
        g.setColour (juce::Colour (Pad::text));
        g.setFont (14.0f);
        g.drawText (juce::String ("B") + juce::String (b), cell, juce::Justification::centred);
    }

    // ---- the pattern settings row: length + swing ----
    {
        const auto lengthCell = geometry.lengthCell();
        g.setColour (juce::Colour (Pad::buttonIdle));
        g.fillRect (lengthCell);
        g.setColour (juce::Colour (Pad::text));
        g.setFont (monoFont (14.0f));
        const int lengthValue = drag == Drag::settingsLength ? dragPreview : pattern.length;
        g.drawText (juce::String::formatted ("LEN %d", lengthValue), lengthCell, juce::Justification::centred);

        const auto swingCell = geometry.swingCell();
        g.setColour (juce::Colour (Pad::buttonIdle));
        g.fillRect (swingCell);
        g.setColour (juce::Colour (Pad::text));
        g.setFont (monoFont (14.0f));
        const int swingValue = drag == Drag::settingsSwing ? dragPreview : pattern.swing;
        g.drawText (juce::String::formatted ("SWING %d%%", swingValue), swingCell, juce::Justification::centred);
    }

    // ---- the record/quantise row (story 10, dual edit surfaces — the same
    // commands the transport Q drawer issues; the doc value is the one home):
    // count-in bars, quantise strength, the note-repeat toggle, quantise-now.
    // The RT-teal token marks only the note-repeat toggle's engine-confirmed
    // active state.
    {
        const auto inCell = geometry.countInCell();
        g.setColour (juce::Colour (Pad::buttonIdle));
        g.fillRect (inCell);
        g.setColour (juce::Colour (Pad::text));
        g.setFont (monoFont (14.0f));
        const int countInValue = drag == Drag::settingsCountIn ? dragPreview : pattern.countInBars;
        g.drawText (juce::String::formatted ("IN %d", countInValue), inCell, juce::Justification::centred);

        const auto strengthCell = geometry.strengthCell();
        g.setColour (juce::Colour (Pad::buttonIdle));
        g.fillRect (strengthCell);
        g.setColour (juce::Colour (Pad::text));
        g.setFont (monoFont (14.0f));
        const int strengthValue = drag == Drag::settingsStrength ? dragPreview : pattern.quantiseStrength;
        g.drawText (juce::String::formatted ("Q %d%%", strengthValue), strengthCell, juce::Justification::centred);

        const auto repeatCell = geometry.repeatCell();
        g.setColour (juce::Colour (pattern.noteRepeatEnabled ? Pad::tierActive : Pad::buttonIdle));
        g.fillRect (repeatCell);
        g.setColour (juce::Colour (Pad::text));
        g.setFont (monoFont (13.0f));
        g.drawText ("REPEAT", repeatCell, juce::Justification::centred);

        const auto nowCell = geometry.quantiseNowCell();
        g.setColour (juce::Colour (Pad::buttonIdle));
        g.fillRect (nowCell);
        g.setColour (juce::Colour (Pad::tierActive));
        g.setFont (monoFont (13.0f));
        g.drawText ("Q>NOW", nowCell, juce::Justification::centred);
    }

    // ---- the step grid: 16 pad rows × the pattern's columns ----
    for (int row = 0; row < gc::core::kPadsPerBank; ++row)
    {
        g.setColour (juce::Colour (Pad::rowStripe));
        g.fillRect (geometry.rowLabel (row));
        g.setColour (juce::Colour (Pad::detailText));
        g.setFont (monoFont (12.0f));
        g.drawText (juce::String (bank * gc::core::kPadsPerBank + row), geometry.rowLabel (row),
                    juce::Justification::centred);
    }

    for (int row = 0; row < gc::core::kPadsPerBank; ++row)
        for (int col = 0; col < pattern.length; ++col)
        {
            const auto cell = geometry.gridCell (row, col);
            const auto* step = findStep (bank, row, col);
            g.setColour (juce::Colour (step != nullptr && step->on != 0 ? Pad::padAssigned : Pad::padUnassigned));
            g.fillRect (cell);
            g.setColour (juce::Colour (Pad::buttonIdle));
            g.drawRect (cell.toFloat(), 1.0f);

            if (step == nullptr)
                continue;

            g.setColour (juce::Colour (step->on != 0 ? Pad::text : Pad::detailText));
            if (cell.getWidth() >= 24)
            {
                // The step's velocity badge (the lane's value, mono).
                g.setFont (monoFont (cell.getHeight() >= 24 ? 11.0f : 9.0f));
                g.drawText (juce::String (step->velocity), cell.reduced (2),
                            juce::Justification::bottomLeft);
            }
            // The non-default badges: probability / ratchet / gate, top-right.
            juce::String badges;
            if (step->probability != gc::core::kDefaultStepProbability)
                badges << "P" << step->probability << " ";
            if (step->ratchet != gc::core::kDefaultRatchet)
                badges << "R" << step->ratchet << " ";
            if (step->gate != gc::core::kDefaultStepGatePercent)
                badges << "G" << step->gate;
            if (badges.isNotEmpty() && cell.getWidth() >= 26)
            {
                g.setFont (monoFont (9.0f));
                g.drawText (badges.trim(), cell.reduced (2), juce::Justification::topRight);
            }

            // The amber Accent (ui-framework §2) marks the UI-transient selection.
            if (row == selectedRow && col == selectedStep)
            {
                g.setColour (juce::Colour (Pad::tierActive));
                g.drawRect (cell.toFloat().reduced (1.0f), 2.0f);
            }
        }

    // ---- the velocity lane: one bar per column for the selected row ----
    for (int col = 0; col < pattern.length; ++col)
    {
        const auto bar = geometry.laneBar (col);
        g.setColour (juce::Colour (Pad::rowStripe));
        g.fillRect (bar);
        g.setColour (juce::Colour (Pad::buttonIdle));
        g.drawRect (bar.toFloat(), 1.0f);

        const auto* step = findStep (bank, selectedRow, col);
        if (step == nullptr)
            continue;   // an empty slot's lane stub draws empty (documented: program the step first)

        const int velocity = drag == Drag::lane && col == dragTargetStep
                                 ? dragPreview
                                 : step->velocity;
        const int usable = bar.getHeight() - 8;
        const int barHeight = juce::jlimit (0, usable, velocity * usable / gc::core::kMaxVelocity);
        const auto fill = bar.withTop (bar.getBottom() - barHeight).reduced (1, 0);
        g.setColour (juce::Colour (step->on != 0 ? Pad::padAssigned : Pad::detailText));
        g.fillRect (fill);

        if (bar.getWidth() >= 24)
        {
            g.setColour (juce::Colour (step->on != 0 ? Pad::text : Pad::detailText));
            g.setFont (monoFont (11.0f));
            const juce::Rectangle<int> label (bar.getX(), bar.getY(), bar.getWidth(), 14);
            g.drawText (juce::String (velocity), label.reduced (2, 0), juce::Justification::centred);
        }
    }
    g.setColour (juce::Colour (Pad::detailText));
    g.setFont (11.0f);
    const juce::Rectangle<int> velLabel (6, geometry.laneTop, Geometry::nameCellW, geometry.laneH);
    g.drawText ("VEL", velLabel, juce::Justification::centred);

    // ---- the step editor row: the selected step's fields ----
    static const char* editorNames[Geometry::editorCells] = { "VEL", "PROB", "RATCH", "GATE", "STEP" };
    const auto* selected = findStep (bank, selectedRow, selectedStep);
    for (int i = 0; i < Geometry::editorCells; ++i)
    {
        const auto cell = geometry.editorCell (i);
        g.setColour (juce::Colour (Pad::buttonIdle));
        g.fillRect (cell);
        g.setColour (juce::Colour (Pad::text));
        g.setFont (monoFont (13.0f));

        juce::String text;
        if (selected == nullptr)
            text = editorNames[i];
        else if (i == 0)
            text = juce::String ("VEL ") + juce::String (drag == Drag::editorVelocity ? dragPreview : selected->velocity);
        else if (i == 1)
            text = juce::String ("PROB ") + juce::String (drag == Drag::editorProbability ? dragPreview : selected->probability) + "%";
        else if (i == 2)
            text = juce::String ("RATCH ") + juce::String (drag == Drag::editorRatchet ? dragPreview : selected->ratchet);
        else if (i == 3)
            text = juce::String ("GATE ") + juce::String (drag == Drag::editorGate ? dragPreview : selected->gate) + "%";
        else
        {
            text = selected->on != 0 ? "ON" : "OFF";
            g.setColour (juce::Colour (selected->on != 0 ? Pad::buttonActive : Pad::buttonIdle));
        }
        g.drawText (text, cell, juce::Justification::centred);
    }

    // ---- the playhead column (RT telemetry; the padPlaying token is reserved
    // for exactly this) ----
    const int slot = playheadSlot();
    if (slot >= 0 && slot < pattern.length)
    {
        g.setColour (juce::Colour (Pad::padPlaying));
        g.fillRect (geometry.gridCell (0, slot).withHeight (gc::core::kPadsPerBank * Geometry::rowHeight (getHeight())).withWidth (2));
        g.fillRect (geometry.laneBar (slot).withWidth (2));
    }
}

//==============================================================================
// Gestures: a tap selects (and hands empty-slot taps to the shell); a vertical
// drag previews locally and commits exactly ONE command on release (AD-10).
//==============================================================================
void Sequencer::mouseDown (const juce::MouseEvent& event)
{
    if (! event.mods.isLeftButtonDown())
        return;
    const auto position = event.position.toInt();

    // The bank row (UI-transient; the selection's row/slot meaning re-targets
    // the new bank's pads naturally).
    for (int b = 0; b < gc::core::kPadBanks; ++b)
        if (geometry.bankCell (b).contains (position))
        {
            bank = b;
            repaint();
            return;
        }

    // The settings row (armed drags).
    if (geometry.lengthCell().contains (position))
    {
        armDrag (Drag::settingsLength, event.position, pattern.length);
        return;
    }
    if (geometry.swingCell().contains (position))
    {
        armDrag (Drag::settingsSwing, event.position, pattern.swing);
        return;
    }

    // The record/quantise row (story 10): the two drag cells arm; the toggle
    // and quantise-now are taps (one command each, explicit target — the
    // unchanged-value discipline keeps a re-tap of an already-active toggle
    // from pushing a no-op entry).
    if (geometry.countInCell().contains (position))
    {
        armDrag (Drag::settingsCountIn, event.position, pattern.countInBars);
        return;
    }
    if (geometry.strengthCell().contains (position))
    {
        armDrag (Drag::settingsStrength, event.position, pattern.quantiseStrength);
        return;
    }
    if (geometry.repeatCell().contains (position))
    {
        // The explicit target derives from the OPPOSITE of the fed state
        // (loopback-1): a tap on an enabled repeat disables it.
        if (pattern.noteRepeatEnabled != true)
            listener.sequencerNoteRepeatSet (true);
        else
            listener.sequencerNoteRepeatSet (false);
        return;
    }
    if (geometry.quantiseNowCell().contains (position))
    {
        listener.sequencerQuantiseNow();
        return;
    }

    // The grid: a tap selects (and an EMPTY slot's tap leaves through the
    // listener — the shell programs it with the documented defaults).
    for (int row = 0; row < gc::core::kPadsPerBank; ++row)
        for (int col = 0; col < pattern.length; ++col)
            if (geometry.gridCell (row, col).contains (position))
            {
                selectedRow = row;
                selectedStep = col;
                if (findStep (bank, row, col) == nullptr)
                    listener.sequencerCellTapped (bank, row, col);
                repaint();
                return;
            }

    // The velocity lane: a vertical drag on a programmed slot's bar.
    for (int col = 0; col < pattern.length; ++col)
        if (geometry.laneBar (col).contains (position))
        {
            if (findStep (bank, selectedRow, col) == nullptr)
                return;   // an empty slot's lane stub does not drag (documented)
            dragTargetPad = selectedRow;
            dragTargetStep = col;
            armDrag (Drag::lane, event.position, findStep (bank, selectedRow, col)->velocity);
            return;
        }

    // The step editor: the ON/OFF toggle is a tap; the value cells arm drags.
    const auto* selected = findStep (bank, selectedRow, selectedStep);
    if (selected == nullptr)
        return;
    if (geometry.editorCell (4).contains (position))
    {
        listener.sequencerStepEdited (bank, selectedRow, selectedStep, (int) StepField::on,
                                      selected->on != 0 ? 0 : 1);
        return;
    }
    if (geometry.editorCell (0).contains (position))
        armDrag (Drag::editorVelocity, event.position, selected->velocity);
    else if (geometry.editorCell (1).contains (position))
        armDrag (Drag::editorProbability, event.position, selected->probability);
    else if (geometry.editorCell (2).contains (position))
        armDrag (Drag::editorRatchet, event.position, selected->ratchet);
    else if (geometry.editorCell (3).contains (position))
        armDrag (Drag::editorGate, event.position, selected->gate);
}

void Sequencer::mouseDrag (const juce::MouseEvent& event)
{
    if (drag == Drag::none)
        return;
    const auto dy = dragStart.getY() - event.position.getY();   // up increases
    switch (drag)
    {
        case Drag::lane:
            dragPreview = juce::jlimit (gc::core::kMinStepVelocity, gc::core::kMaxVelocity,
                                        dragStartValue + (int) (dy + 0.5f));
            break;
        case Drag::editorVelocity:
            dragPreview = juce::jlimit (gc::core::kMinStepVelocity, gc::core::kMaxVelocity,
                                        dragStartValue + (int) (dy + 0.5f));
            break;
        case Drag::editorProbability:
            dragPreview = juce::jlimit (gc::core::kMinStepProbability, gc::core::kMaxStepProbability,
                                        dragStartValue + (int) (dy / 2.0f + 0.5f));
            break;
        case Drag::editorRatchet:
            dragPreview = juce::jlimit (gc::core::kMinRatchet, gc::core::kMaxRatchet,
                                        dragStartValue + (int) (dy / 12.0f + 0.5f));
            break;
        case Drag::editorGate:
            dragPreview = juce::jlimit (gc::core::kMinStepGatePercent, gc::core::kMaxStepGatePercent,
                                        dragStartValue + (int) (dy / 2.0f + 0.5f));
            break;
        case Drag::settingsLength:
            dragPreview = juce::jlimit (gc::core::kMinPatternLength, gc::core::kMaxPatternLength,
                                        dragStartValue + (int) (dy / 4.0f + 0.5f));
            break;
        case Drag::settingsSwing:
            dragPreview = juce::jlimit (gc::core::kMinSwingPercent, gc::core::kMaxSwingPercent,
                                        dragStartValue + (int) (dy / 2.0f + 0.5f));
            break;
        case Drag::settingsCountIn:
            // Story 10: a deliberate slow drag for the 0..2 bar range.
            dragPreview = juce::jlimit (gc::core::kMinCountInBars, gc::core::kMaxCountInBars,
                                        dragStartValue + (int) (dy / 16.0f + 0.5f));
            break;
        case Drag::settingsStrength:
            dragPreview = juce::jlimit (gc::core::kMinQuantiseStrength, gc::core::kMaxQuantiseStrength,
                                        dragStartValue + (int) (dy / 2.0f + 0.5f));
            break;
        case Drag::none:
            break;
    }
    repaint();
}

void Sequencer::mouseUp (const juce::MouseEvent& event)
{
    const Drag kind = drag;
    if (kind == Drag::none)
        return;
    // One command per gesture: commit the drag's final value on release —
    // and only when it differs from the stored one (an unchanged drag is a
    // no-op, never a command — the identity refusal stays a backstop).
    mouseDrag (event);   // the last position may not have produced a drag event
    const int value = dragPreview;
    drag = Drag::none;
    dragPreview = 0;

    const auto* laneTarget = kind == Drag::lane ? findStep (bank, dragTargetPad, dragTargetStep) : nullptr;
    const auto* edited = kind >= Drag::editorVelocity && kind <= Drag::editorGate
                             ? findStep (bank, selectedRow, selectedStep)
                             : nullptr;

    switch (kind)
    {
        case Drag::lane:
            if (laneTarget != nullptr && value != laneTarget->velocity)
                listener.sequencerLaneCommitted (bank, dragTargetPad, dragTargetStep, value);
            break;
        case Drag::editorVelocity:
            if (edited != nullptr && value != edited->velocity)
                listener.sequencerStepEdited (bank, selectedRow, selectedStep, (int) StepField::velocity, value);
            break;
        case Drag::editorProbability:
            if (edited != nullptr && value != edited->probability)
                listener.sequencerStepEdited (bank, selectedRow, selectedStep, (int) StepField::probability, value);
            break;
        case Drag::editorRatchet:
            if (edited != nullptr && value != edited->ratchet)
                listener.sequencerStepEdited (bank, selectedRow, selectedStep, (int) StepField::ratchet, value);
            break;
        case Drag::editorGate:
            if (edited != nullptr && value != edited->gate)
                listener.sequencerStepEdited (bank, selectedRow, selectedStep, (int) StepField::gate, value);
            break;
        case Drag::settingsLength:
            if (value != pattern.length)
                listener.sequencerLengthSet (value);
            break;
        case Drag::settingsSwing:
            if (value != pattern.swing)
                listener.sequencerSwingSet (value);
            break;
        case Drag::settingsCountIn:
            if (value != pattern.countInBars)
                listener.sequencerCountInSet (value);
            break;
        case Drag::settingsStrength:
            if (value != pattern.quantiseStrength)
                listener.sequencerQuantiseStrengthSet (value);
            break;
        case Drag::none:
            break;
    }
    repaint();
}

bool Sequencer::armDrag (Drag kind, juce::Point<float> position, int startValue)
{
    drag = kind;
    dragStart = position;
    dragStartValue = startValue;
    dragPreview = startValue;
    repaint();
    return true;
}
} // namespace gc::ui

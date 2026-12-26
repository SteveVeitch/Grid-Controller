#include "ui/Sequencer.h"

#include <algorithm>

#include "project/PatternFile.h"
#include "base/String.h"
#include "base/StringArray.h"
#include "base/Math.h"
#include "ToolkitTextBridge.h"

namespace gc::ui
{
using Pad = PadUiColours;

namespace
{
using StepCell = gc::ui::Sequencer::StepCell;
using PatternSummary = gc::ui::Sequencer::PatternSummary;

int noteRecordCount (int bankIn, int padIn, int stepIn, const PatternSummary& pattern)
{
    int count = 0;
    const std::size_t bound = std::min<std::size_t> (pattern.steps.size(), gc::core::kMaxPatternSteps);
    for (std::size_t i = 0; i < bound; ++i)
        if (pattern.steps[i].bank == bankIn && pattern.steps[i].pad == padIn
            && pattern.steps[i].stepIndex == stepIn && pattern.steps[i].note != gc::core::kNoteUnset)
            ++count;
    return count;
}
} // namespace

//==============================================================================
// Story 36: the grid cell's marks (the paint and the tests' one seam).
//==============================================================================
Sequencer::CellMarks Sequencer::cellMarks (int row, int col) const
{
    CellMarks marks;
    marks.noteCount = noteRecordCount (bank, row, col, pattern);
    const auto* drum = findDrumRecord (bank, row, col);
    if (drum != nullptr)
    {
        marks.probability = drum->probability != gc::core::kDefaultStepProbability;
        marks.ratchet = drum->ratchet != gc::core::kDefaultRatchet;
        marks.length = drum->length != gc::core::kStepLengthNatural;
    }
    return marks;
}

//==============================================================================
// resizes(): the geometry is the one computed layout (the shared-geometry
// pattern: paint and hit-testing both read it, and the headless tests mirror
// it). resized() only — nothing restarts.
//==============================================================================
void Sequencer::resized()
{
    recomputeGeometry (geometry.firstCol);
    if (patternNameField.isVisible())
        patternNameField.setBounds (patternNameFieldCell());
}

void Sequencer::setupPatternNameField()
{
    patternNameField.setColour (juce::TextEditor::backgroundColourId, juce::Colour (Pad::paneBackground));
    patternNameField.setColour (juce::TextEditor::outlineColourId, juce::Colour (Pad::rowStripe));
    patternNameField.setColour (juce::TextEditor::focusedOutlineColourId, juce::Colour (Pad::tierActive));
    patternNameField.setColour (juce::TextEditor::textColourId, juce::Colour (Pad::text));
    patternNameField.setFont (juce::FontOptions (14.0f));
    patternNameField.setTextToShowWhenEmpty ("pattern name", juce::Colour (Pad::detailText));
    patternNameField.onTextChange = [this]
    {
        if (patternSaveRefusal_.isNotEmpty())
        {
            patternSaveRefusal_.clear();
            patternNameField.setColour (juce::TextEditor::outlineColourId, juce::Colour (Pad::rowStripe));
            repaint();
        }
    };
    patternNameField.setVisible (false);
    addChildComponent (patternNameField);
}

void Sequencer::setPresetCardStage (PresetCard stage)
{
    const bool wasSaving = patternNameField.isVisible();
    presetCard = stage;
    const bool saving = stage == PresetCard::patternSave;
    if (wasSaving && ! saving)
        patternNameField.giveAwayKeyboardFocus();   // no lingering soft keyboard after DONE/CANCEL/OVERWRITE
    if (patternNameField.isVisible() != saving)
    {
        patternNameField.setVisible (saving);
        if (saving)
            patternNameField.setBounds (patternNameFieldCell());
    }
    repaint();
}

//==============================================================================
// Story 9a: the ONE geometry path. The raw zoom feeds Geometry::compute (which
// clamps it and the window); the changed flag keeps repaints honest.
//==============================================================================
bool Sequencer::recomputeGeometry (int firstColIn)
{
    const int oldColWidth = geometry.colWidthPx;
    const auto next = Geometry::compute (getWidth(), getHeight(), pattern.length, zoom, firstColIn);
    const bool changed = next.colWidthPx != geometry.colWidthPx
                         || next.firstCol != geometry.firstCol
                         || next.width != geometry.width
                         || next.height != geometry.height
                         || next.length != geometry.length
                         || next.gridTop != geometry.gridTop;
    geometry = next;
    zoom = geometry.zoom;   // the clamped raw factor (a length change re-clamps it)
    if (geometry.colWidthPx != oldColWidth)
        panWheelRemainder = 0.0f;
    return changed;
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
        g.drawText (toolkitText (gc::String ("B") + gc::String (b)), cell, juce::Justification::centred);
    }

    // ---- the pattern settings row: length + swing ----
    {
        const auto lengthCell = geometry.lengthCell();
        g.setColour (juce::Colour (Pad::buttonIdle));
        g.fillRect (lengthCell);
        g.setColour (juce::Colour (Pad::text));
        g.setFont (monoFont (14.0f));
        const int lengthValue = drag == Drag::settingsLength ? dragPreview : pattern.length;
        g.drawText (toolkitText (gc::String::formatted ("LEN %d", lengthValue)), lengthCell, juce::Justification::centred);

        const auto swingCell = geometry.swingCell();
        g.setColour (juce::Colour (Pad::buttonIdle));
        g.fillRect (swingCell);
        g.setColour (juce::Colour (Pad::text));
        g.setFont (monoFont (14.0f));
        const int swingValue = drag == Drag::settingsSwing ? dragPreview : pattern.swing;
        g.drawText (toolkitText (gc::String::formatted ("SWING %d%%", swingValue)), swingCell, juce::Justification::centred);

        // Story 30: the pattern-length stepper cells (- and +). A stepper that
        // cannot move further paints dimmed and issues nothing (the tempo
        // drawer's bound rule).
        const auto minusCell = geometry.lengthMinusCell();
        const bool minusInert = ladderDown (pattern.length) == pattern.length;
        g.setColour (juce::Colour (Pad::buttonIdle));
        g.fillRect (minusCell);
        g.setColour (juce::Colour (minusInert ? Pad::detailText : Pad::text));
        g.setFont (monoFont (16.0f));
        g.drawText (toolkitText ("-"), minusCell, juce::Justification::centred);

        const auto plusCell = geometry.lengthPlusCell();
        const bool plusInert = ladderUp (pattern.length) == pattern.length;
        g.setColour (juce::Colour (Pad::buttonIdle));
        g.fillRect (plusCell);
        g.setColour (juce::Colour (plusInert ? Pad::detailText : Pad::text));
        g.setFont (monoFont (16.0f));
        g.drawText (toolkitText ("+"), plusCell, juce::Justification::centred);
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
        g.drawText (toolkitText (gc::String::formatted ("IN %d", countInValue)), inCell, juce::Justification::centred);

        const auto strengthCell = geometry.strengthCell();
        g.setColour (juce::Colour (Pad::buttonIdle));
        g.fillRect (strengthCell);
        g.setColour (juce::Colour (Pad::text));
        g.setFont (monoFont (14.0f));
        const int strengthValue = drag == Drag::settingsStrength ? dragPreview : pattern.quantiseStrength;
        g.drawText (toolkitText (gc::String::formatted ("Q %d%%", strengthValue)), strengthCell, juce::Justification::centred);

        const auto repeatCell = geometry.repeatCell();
        g.setColour (juce::Colour (pattern.noteRepeatEnabled ? Pad::tierActive : Pad::buttonIdle));
        g.fillRect (repeatCell);
        g.setColour (juce::Colour (Pad::text));
        g.setFont (monoFont (13.0f));
        g.drawText (toolkitText ("REPEAT"), repeatCell, juce::Justification::centred);

        const auto nowCell = geometry.quantiseNowCell();
        g.setColour (juce::Colour (Pad::buttonIdle));
        g.fillRect (nowCell);
        g.setColour (juce::Colour (Pad::tierActive));
        g.setFont (monoFont (13.0f));
        g.drawText (toolkitText ("Q>NOW"), nowCell, juce::Justification::centred);

        // Story 20: the preset chooser's entry cell.
        const auto presetCell = geometry.presetCell();
        g.setColour (juce::Colour (presetCard == PresetCard::closed ? Pad::buttonIdle : Pad::buttonActive));
        g.fillRect (presetCell);
        g.setColour (juce::Colour (Pad::text));
        g.setFont (monoFont (13.0f));
        g.drawText (toolkitText ("PRESET"), presetCell, juce::Justification::centred);
    }

    // ---- Story 9a: the beat header (data display at 24 px — absolute beat
    // numbers per beat group, bar starts in the text token, the effective zoom
    // in the name cell). Clipped to the header's grid area so a scrolled group
    // never paints over the row labels.
    {
        const auto readout = geometry.zoomReadoutCell();
        g.setColour (juce::Colour (Pad::rowStripe));
        g.fillRect (readout);
        g.setColour (juce::Colour (geometry.zoomed() ? Pad::text : Pad::detailText));
        g.setFont (monoFont (10.0f));
        g.drawText (toolkitText (gc::String::formatted ("x%.1f", geometry.effectiveZoom())), readout,
                    juce::Justification::centred);

        const auto header = geometry.beatHeaderBounds().withTrimmedLeft (Geometry::nameCellW);
        g.saveState();
        g.reduceClipRegion (header);
        const int firstBeatCol = (geometry.firstCol / gc::core::kSixteenthsPerBeat)
                                     * gc::core::kSixteenthsPerBeat;
        for (int start = firstBeatCol; start < pattern.length; start += gc::core::kSixteenthsPerBeat)
        {
            const auto cell = geometry.beatGroupCell (start);
            if (cell.getWidth() <= 0)
                continue;
            g.setColour (juce::Colour (Geometry::isBarBoundary (start) ? Pad::text : Pad::detailText));
            g.setFont (monoFont (10.0f));
            g.drawText (toolkitText (gc::String (Geometry::beatNumberForColumn (start))), cell.reduced (2, 0),
                        juce::Justification::centredLeft);
        }
        g.restoreState();
    }

    // ---- the step grid: 16 pad rows × the pattern's visible columns ----
    for (int row = 0; row < gc::core::kPadsPerBank; ++row)
    {
        g.setColour (juce::Colour (Pad::rowStripe));
        g.fillRect (geometry.rowLabel (row));
        g.setColour (juce::Colour (Pad::detailText));
        g.setFont (monoFont (12.0f));
        g.drawText (toolkitText (gc::String (bank * gc::core::kPadsPerBank + row)), geometry.rowLabel (row),
                    juce::Justification::centred);
    }

    g.saveState();
    g.reduceClipRegion (geometry.gridBounds());
    for (int row = 0; row < gc::core::kPadsPerBank; ++row)
        for (int col = geometry.firstCol; col <= geometry.lastVisibleColumn(); ++col)
        {
            const auto cell = geometry.gridCell (row, col);
            // Story 36: the grid cell is the DRUM record; a melodic row's
            // note-only slot paints the bottom bar instead. The melodic truth
            // is PER ROW (the shell feeds the bank's mask), not the selected
            // row's flag applied to every row.
            const auto* step = findDrumRecord (bank, row, col);
            const bool melodicRow = rowIsMelodic (row);
            int noteCount = 0;
            if (step == nullptr && melodicRow)
                noteCount = noteRecordCount (bank, row, col, pattern);
            const bool noteSlot = melodicRow && step == nullptr && noteCount > 0;
            CellMarks marks {};
            if (step != nullptr)
            {
                marks.probability = step->probability != gc::core::kDefaultStepProbability;
                marks.ratchet = step->ratchet != gc::core::kDefaultRatchet;
                marks.length = step->length != gc::core::kStepLengthNatural;
            }
            else if (noteSlot)
            {
                marks.noteCount = noteCount;
            }
            g.setColour (juce::Colour (step != nullptr && step->on != 0 ? Pad::padAssigned : Pad::padUnassigned));
            g.fillRect (cell);
            g.setColour (juce::Colour (Pad::buttonIdle));
            g.drawRect (cell.toFloat(), 1.0f);

            if (step != nullptr)
            {
                g.setColour (juce::Colour (step->on != 0 ? Pad::text : Pad::detailText));
                if (cell.getWidth() >= 24)
                {
                    // The step's velocity badge (the lane's value, mono).
                    g.setFont (monoFont (cell.getHeight() >= 24 ? 11.0f : 9.0f));
                    g.drawText (toolkitText (gc::String (step->velocity)), cell.reduced (2),
                                juce::Justification::bottomLeft);
                }
                // The non-default badges: probability / ratchet / length, top-right.
                gc::String badges;
                if (step->probability != gc::core::kDefaultStepProbability)
                    badges << "P" << step->probability << " ";
                if (step->ratchet != gc::core::kDefaultRatchet)
                    badges << "R" << step->ratchet << " ";
                if (step->length != gc::core::kStepLengthNatural)
                    badges << "L" << step->length;
                if (badges.isNotEmpty() && cell.getWidth() >= 26)
                {
                    g.setFont (monoFont (9.0f));
                    g.drawText (toolkitText (badges.trim()), cell.reduced (2), juce::Justification::topRight);
                }
                else if (cell.getWidth() >= 6 && cell.getWidth() < 26)
                {
                    // Story 36: narrow cells paint the three top-edge marks
                    // (probability left third, ratchet middle, length right).
                    const int thirdW = cell.getWidth() / 3;
                    const int x0 = cell.getX();
                    const int x1 = x0 + thirdW;
                    const int x2 = cell.getX() + (2 * cell.getWidth()) / 3;
                    const int x3 = cell.getRight();
                    const int y = cell.getY();
                    g.setColour (juce::Colour (Pad::tierActive));
                    if (marks.probability)
                        g.fillRect (x0, y, x1 - x0, 3);
                    if (marks.ratchet)
                        g.fillRect (x1, y, x2 - x1, 3);
                    if (marks.length)
                        g.fillRect (x2, y, x3 - x2, 3);
                }
            }
            else if (noteSlot)
            {
                // Story 36: a melodic slot holding note records paints a 3 px
                // bar along the bottom edge; wide cells show the note count.
                g.setColour (juce::Colour (Pad::text));
                g.fillRect (cell.getX(), cell.getBottom() - 3, cell.getWidth(), 3);
                if (cell.getWidth() >= 26)
                {
                    g.setFont (monoFont (9.0f));
                    auto textCell = cell.withBottom (cell.getBottom() - 3).reduced (2, 0);
                    g.drawText (toolkitText (gc::String ("N") + gc::String (marks.noteCount)), textCell,
                                juce::Justification::bottomRight);
                }
            }

            // The amber Accent (ui-framework §2) marks the UI-transient selection.
            if (row == selectedRow && col == selectedStep)
            {
                g.setColour (juce::Colour (Pad::tierActive));
                g.drawRect (cell.toFloat().reduced (1.0f), 2.0f);
            }
        }
    g.restoreState();

    // ---- the velocity lane: one bar per visible column for the selected row ----
    g.saveState();
    g.reduceClipRegion (geometry.laneBounds());
    for (int col = geometry.firstCol; col <= geometry.lastVisibleColumn(); ++col)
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
        const int barHeight = gc::clamp (0, usable, velocity * usable / gc::core::kMaxVelocity);
        const auto fill = bar.withTop (bar.getBottom() - barHeight).reduced (1, 0);
        g.setColour (juce::Colour (step->on != 0 ? Pad::padAssigned : Pad::detailText));
        g.fillRect (fill);

        if (bar.getWidth() >= 24)
        {
            g.setColour (juce::Colour (step->on != 0 ? Pad::text : Pad::detailText));
            g.setFont (monoFont (11.0f));
            const juce::Rectangle<int> label (bar.getX(), bar.getY(), bar.getWidth(), 14);
            g.drawText (toolkitText (gc::String (velocity)), label.reduced (2, 0), juce::Justification::centred);
        }
    }
    g.restoreState();
    g.setColour (juce::Colour (Pad::detailText));
    g.setFont (11.0f);
    const juce::Rectangle<int> velLabel (6, geometry.laneTop, Geometry::nameCellW, geometry.laneH);
    g.drawText (toolkitText ("VEL"), velLabel, juce::Justification::centred);

    // ---- Story 9a: the bar separators (every 4 beats; drawn after the grid
    // and lane so they stay visible) ----
    {
        const int barStride = gc::core::kSixteenthsPerBeat * gc::core::kMetronomeBeatsPerBar;
        const int firstBarCol = (geometry.firstCol / barStride) * barStride;
        g.saveState();
        g.reduceClipRegion (geometry.columnsBounds());
        for (int b = firstBarCol; b < pattern.length; b += barStride)
        {
            g.setColour (juce::Colour (Pad::text));
            g.fillRect (geometry.columnLeft (b), geometry.beatTop, 1,
                        geometry.laneTop + Geometry::laneH - geometry.beatTop);
        }
        g.restoreState();
    }

    // ---- the step editor row: the selected step's fields ----
    static const char* editorNames[Geometry::editorCells] = { "VEL", "PROB", "RATCH", "LEN", "STEP", "DEL" };
    // Story 12: a melodic row's selected RECORD (note-qualified) drives the
    // editor row; the drum selection reads the slot's drum record.
    const auto* selected = (rowMelodic && selectedNote_ != gc::core::kNoteUnset)
                               ? findNoteRecord (bank, selectedRow, selectedStep, selectedNote_)
                               : findStep (bank, selectedRow, selectedStep);
    for (int i = 0; i < Geometry::editorCells; ++i)
    {
        const auto cell = geometry.editorCell (i);
        g.setColour (juce::Colour (Pad::buttonIdle));
        g.fillRect (cell);
        g.setColour (juce::Colour (Pad::text));
        g.setFont (monoFont (13.0f));

        gc::String text;
        if (selected == nullptr)
            text = editorNames[i];
        else if (i == 0)
            text = gc::String ("VEL ") + gc::String (drag == Drag::editorVelocity ? dragPreview : selected->velocity);
        else if (i == 1)
            text = gc::String ("PROB ") + gc::String (drag == Drag::editorProbability ? dragPreview : selected->probability) + "%";
        else if (i == 2)
            text = gc::String ("RATCH ") + gc::String (drag == Drag::editorRatchet ? dragPreview : selected->ratchet);
        else if (i == 3)
        {
            // Story 21: the LEN cell - natural reads FULL, otherwise the length
            // in percent of one 16th (which may exceed 100 across the bar line).
            const int shown = drag == Drag::editorLength ? dragPreview : selected->length;
            text = shown == gc::core::kStepLengthNatural ? gc::String ("LEN FULL")
                                                        : gc::String ("LEN ") + gc::String (shown) + "%";
        }
        else if (i == 4)
        {
            text = selected->on != 0 ? "ON" : "OFF";
            g.setColour (juce::Colour (selected->on != 0 ? Pad::buttonActive : Pad::buttonIdle));
        }
        else
        {
            // The DEL cell: live only with a selection (a destructive cell is
            // never ambiguous), drawn in the danger token the ui-framework
            // reserves for refusals/destructive actions.
            text = editorNames[i];
            if (selected != nullptr)
                g.setColour (juce::Colour (Pad::dangerRefusal));
        }
        // Story 21 follow-up (hands-check ledger): at the 355 px cover width the
        // cells are 53 px wide and "PROB 100%" ellipsized to "PROB 1...". The
        // single-line fitted draw shrinks only the strings that do not fit
        // (the same pattern the preset card uses), so the full value is always
        // readable and the short cells keep the 13 px font unchanged.
        g.drawFittedText (toolkitText (text), cell.reduced (2, 0), juce::Justification::centred, 1, 0.7f);
    }

    // ---- Story 12: the note editor (CAP-5's note lane) — the melodic row's
    // records surface. The records are cells in the step × note grid
    // (horizontal = the steps, vertical = the note axis over the mapped
    // range, the highest key on top); the selected record drives the editor
    // row above and the velocity lane. Vertical scroll only (the §5 rule).
    // A drum row renders no note strip at all (the drum lane/editor surface
    // is exactly story 10's).
    if (rowMelodic)
    {
        auto strip = juce::Rectangle<int> (6, geometry.noteTop, getWidth() - 12, geometry.noteH);
        g.saveState();
        g.reduceClipRegion (strip);   // the axis scrolls within the strip (vertical only)
        g.setColour (juce::Colour (Pad::background));
        g.fillRect (strip);

        // The record cells: every note-keyed record of the selected row.
        // Story 12: the live NOTE-MOVE drag renders the dragged record at its
        // PREVIEWED note row (the non-undoable preview — the owner never
        // drags blind); its old row draws empty until the commit lands.
        for (const auto& record : pattern.steps)
        {
            if (record.bank != bank || record.pad != selectedRow || record.note == gc::core::kNoteUnset
                || ! geometry.columnVisible (record.stepIndex))
                continue;
            const bool beingMoved = drag == Drag::noteMove && record.stepIndex == dragTargetStep
                                        && record.note == dragTargetNote;
            const int renderedNote = beingMoved ? dragPreview : record.note;   // the previewed note while dragging
            const auto cell = geometry.noteCell (record.stepIndex, renderedNote, noteKeyBase, noteScrollY);
            if (! strip.intersects (cell))
                continue;
            const bool isSelected = record.stepIndex == selectedStep && record.note == selectedNote_;
            const int velocity = (drag == Drag::noteLane && record.stepIndex == dragTargetStep
                                       && record.note == dragTargetNote)
                                     ? dragPreview
                                     : record.velocity;
            // The cell's fill = the velocity (the lane's value IS the fill).
            const int barHeight = gc::clamp (0, cell.getHeight(), velocity * cell.getHeight() / gc::core::kMaxVelocity);
            auto fill = cell.withTop (cell.getBottom() - barHeight).reduced (1, 0);
            g.setColour (juce::Colour (beingMoved ? Pad::tierActive : record.on != 0 ? Pad::padAssigned : Pad::detailText));
            g.fillRect (fill);
            g.setColour (juce::Colour (Pad::buttonIdle));
            g.drawRect (cell.toFloat(), 1.0f);
            g.setColour (juce::Colour (Pad::text));
            g.setFont (monoFont (11.0f));
            g.drawText (toolkitText (gc::String (renderedNote)), cell.reduced (2), juce::Justification::topLeft);
            if (isSelected && ! beingMoved)
            {
                g.setColour (juce::Colour (Pad::tierActive));
                g.drawRect (cell.toFloat().reduced (1.0f), 2.0f);
            }
        }
        g.restoreState();

        g.setColour (juce::Colour (Pad::detailText));
        g.setFont (monoFont (11.0f));
        g.drawText (toolkitText ("NOTE"), juce::Rectangle<int> (6, geometry.noteTop, Geometry::nameCellW, geometry.noteH),
                    juce::Justification::centred);
    }

    // ---- the playhead column (RT telemetry; the padPlaying token is reserved
    // for exactly this) ----
    const int slot = playheadSlot();
    if (slot >= 0 && slot < pattern.length && geometry.columnVisible (slot))
    {
        const int x = geometry.columnLeft (slot);
        g.setColour (juce::Colour (Pad::padPlaying));
        // The header tick, the grid column and the lane bar share the one x.
        g.fillRect (x, geometry.beatTop, 2, Geometry::beatHeaderH);
        g.fillRect (x, geometry.gridTop, 2, gc::core::kPadsPerBank * Geometry::rowHeight (getHeight()));
        g.fillRect (x, geometry.laneTop, 2, Geometry::laneH);
    }

    // Story 20: the modal chooser paints last (it veils the pane).
    paintPresetCard (g);
}

//==============================================================================
// Gestures: a tap selects (and hands empty-slot taps to the shell); a vertical
// drag previews locally and commits exactly ONE command on release (AD-10).
//==============================================================================
void Sequencer::mouseDown (const juce::MouseEvent& event)
{
    // Story 9a: any new press invalidates a pending empty-slot tap (and the
    // story-30 stepper's pending release).
    pendingTap.valid = false;
    pendingStepper.valid = false;
    if (! event.mods.isLeftButtonDown())
        return;
    // 2026-12-25 (F166 hands-check): a second finger starts a pinch - cancel
    // whatever the first finger armed and ignore the pointer stream until all
    // fingers are up; mouseMagnify (the shell's pinch bridge) owns the zoom.
    if (pinchGuard.pointerDown (event.source.getIndex()))
    {
        drag = Drag::none;
        dragPreview = 0;
        pendingStepper.valid = false;
        repaint();
        return;
    }
    if (presetCard != PresetCard::closed)
    {
        handlePresetCardPress (event.position.toInt());
        return;
    }
    const auto position = event.position.toInt();

    // The bank row (UI-transient; the selection's row/slot meaning re-targets
    // the new bank's pads naturally).
    for (int b = 0; b < gc::core::kPadBanks; ++b)
        if (geometry.bankCell (b).contains (position))
        {
            bank = b;
            noteMoveRefusal_.clear();
            repaint();
            return;
        }

    // Story 30: the pattern-length stepper cells (one command per tap; a tap
    // that would not change the value issues nothing). Story 30 QA: the
    // command fires on RELEASE inside the cell (a pinch or drag cancels).
    if (geometry.lengthMinusCell().contains (position))
    {
        if (ladderDown (pattern.length) != pattern.length)
            pendingStepper = { true, -1, event.position };
        return;
    }
    if (geometry.lengthPlusCell().contains (position))
    {
        if (ladderUp (pattern.length) != pattern.length)
            pendingStepper = { true, 1, event.position };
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

    // Story 20: the PRESET cell opens the chooser (a new press cancels any
    // armed drag or pending tap first).
    if (geometry.presetCell().contains (position))
    {
        drag = Drag::none;
        dragPreview = 0;
        pendingTap.valid = false;
        confirmKind = ConfirmKind::preset;
        setPresetCardStage (PresetCard::families);
        presetPending = -1;
        presetResult = {};
        repaint();
        return;
    }

    // Story 9a: the beat header pans the zoomed grid (inert at fit zoom, where
    // every column already fits). A pan is UI-transient — no command.
    if (geometry.beatHeaderBounds().contains (position))
    {
        if (geometry.zoomed())
            armDrag (Drag::pan, event.position, geometry.firstCol);
        return;
    }

    // The grid: a tap selects (and an EMPTY slot's tap leaves through the
    // listener — the shell programs it with the documented defaults). Only the
    // VISIBLE window is hit-tested: an off-window column's rect can overlap the
    // row-label gutter.
    for (int row = 0; row < gc::core::kPadsPerBank; ++row)
        for (int col = geometry.firstCol; col <= geometry.lastVisibleColumn(); ++col)
            if (geometry.gridCell (row, col).contains (position))
            {
                selectedRow = row;
                selectedStep = col;
                // A grid tap addresses the SLOT: the note editor's stale
                // record selection (a melodic row's earlier note-strip pick)
                // must not keep the editor pointed at another record.
                selectedNote_ = gc::core::kNoteUnset;
                noteMoveRefusal_.clear();
                if (findStep (bank, row, col) == nullptr)
                {
                    // Story 9a: commit the empty-slot tap on RELEASE (a pinch
                    // whose first finger lands here cancels it in mouseMagnify;
                    // a drag beyond the slop cancels it too).
                    pendingTap = { true, bank, row, col, event.position };
                }
                repaint();
                return;
            }

    // The velocity lane: a vertical drag on a programmed slot's bar.
    // Story 12: a MELODIC row with a selected note record drags the lane
    // NOTE-qualified (the record's velocity through the one command path).
    for (int col = geometry.firstCol; col <= geometry.lastVisibleColumn(); ++col)
        if (geometry.laneBar (col).contains (position))
        {
            if (rowMelodic && selectedNote_ != gc::core::kNoteUnset)
            {
                const auto* record = findNoteRecord (bank, selectedRow, selectedStep, selectedNote_);
                if (record == nullptr)
                    return;   // the selected record vanished from the mirror (the feed lags): nothing to drag
                dragTargetPad = selectedRow;
                dragTargetStep = record->stepIndex;
                dragTargetNote = selectedNote_;
                armDrag (Drag::noteLane, event.position, record->velocity);
                return;
            }
            if (findStep (bank, selectedRow, col) == nullptr)
                return;   // an empty slot's lane stub does not drag (documented)
            dragTargetPad = selectedRow;
            dragTargetStep = col;
            dragTargetNote = gc::core::kNoteUnset;
            armDrag (Drag::lane, event.position, findStep (bank, selectedRow, col)->velocity);
            return;
        }

    // Story 12: the note editor strip (a melodic row only) — a record cell's
    // tap selects it (the editor row + lane follow); the SAME drag arms the
    // note MOVE (the cell's vertical drag previews the target note and
    // commits ONE note-qualified command on release).
    if (rowMelodic)
    {
        auto strip = juce::Rectangle<int> (6, geometry.noteTop, getWidth() - 12, geometry.noteH);
        if (strip.contains (position))
        {
            for (const auto& record : pattern.steps)
            {
                if (record.bank != bank || record.pad != selectedRow || record.note == gc::core::kNoteUnset
                    || ! geometry.columnVisible (record.stepIndex))
                    continue;
                if (geometry.noteCell (record.stepIndex, record.note, noteKeyBase, noteScrollY).contains (position))
                {
                    selectedStep = record.stepIndex;
                    selectedNote_ = record.note;
                    noteMoveRefusal_.clear();
                    dragTargetPad = selectedRow;
                    dragTargetStep = record.stepIndex;
                    dragTargetNote = record.note;
                    armDrag (Drag::noteMove, event.position, record.note);
                    return;
                }
            }
            // Story 19 hands-check (2026-12-11): a touch on the strip's empty
            // space (or its label gutter) arms the note axis's vertical scroll.
            // The Fold7 has no wheel and the lane is a few 44 dp rows over a
            // 128-row axis, so records below the window were unreachable.
            armDrag (Drag::noteScroll, event.position, noteScrollY);
            return;
        }
    }

    // The step editor: the ON/OFF toggle is a tap; the value cells arm drags.
    const auto* selected = (rowMelodic && selectedNote_ != gc::core::kNoteUnset)
                               ? findNoteRecord (bank, selectedRow, selectedStep, selectedNote_)
                               : findStep (bank, selectedRow, selectedStep);
    if (selected == nullptr)
        return;
    const int editNote = selected->note;   // the selected record's note (the sentinel for drums)
    if (geometry.editorCell (Geometry::editorDeleteIndex).contains (position))
    {
        // DEL: remove exactly the record the editor is showing (one
        // note-qualified SetStepCommand to an absent slot — undoable).
        listener.sequencerStepDeleted (bank, selectedRow, selectedStep, editNote);
        return;
    }
    if (geometry.editorCell (4).contains (position))
    {
        listener.sequencerStepEdited (bank, selectedRow, selectedStep, (int) StepField::on,
                                      selected->on != 0 ? 0 : 1, editNote);
        return;
    }
    // Story 21 fix: the editor drags carry the selected record's note identity
    // (the drum sentinel for drum rows, the record's note for a melodic row)
    // through to the release commit - the ON/DEL cells already do; without it
    // a melodic record's field edit is refused by the core's note match.
    if (geometry.editorCell (0).contains (position))
    {
        dragTargetNote = editNote;
        armDrag (Drag::editorVelocity, event.position, selected->velocity);
    }
    else if (geometry.editorCell (1).contains (position))
    {
        dragTargetNote = editNote;
        armDrag (Drag::editorProbability, event.position, selected->probability);
    }
    else if (geometry.editorCell (2).contains (position))
    {
        dragTargetNote = editNote;
        armDrag (Drag::editorRatchet, event.position, selected->ratchet);
    }
    else if (geometry.editorCell (3).contains (position))
    {
        // Story 21: a tap on LEN toggles natural <-> the last non-natural
        // length (the one-touch way back); a drag sets it on the axis.
        lengthAnchor = selected->length != gc::core::kStepLengthNatural ? selected->length : lengthAnchor;
        dragTargetNote = editNote;
        armDrag (Drag::editorLength, event.position, selected->length);
    }
}

void Sequencer::mouseDrag (const juce::MouseEvent& event)
{
    if (pinchGuard.pointerDrag (event.source.getIndex()))
        return;
    if (presetCard != PresetCard::closed)
        return;
    // Story 9a: a press on an empty slot only becomes a tap if the pointer
    // stays inside the slop (a drag away programs nothing).
    if (pendingTap.valid)
    {
        if (event.position.getDistanceFrom (pendingTap.start) > Geometry::tapSlopPx)
            pendingTap.valid = false;
        return;
    }
    if (drag == Drag::none)
        return;
    const auto dy = dragStart.getY() - event.position.getY();   // up increases
    switch (drag)
    {
        case Drag::lane:
            dragPreview = gc::clamp (gc::core::kMinStepVelocity, gc::core::kMaxVelocity,
                                        dragStartValue + (int) (dy + 0.5f));
            break;
        case Drag::editorVelocity:
            dragPreview = gc::clamp (gc::core::kMinStepVelocity, gc::core::kMaxVelocity,
                                        dragStartValue + (int) (dy + 0.5f));
            break;
        case Drag::editorProbability:
            dragPreview = gc::clamp (gc::core::kMinStepProbability, gc::core::kMaxStepProbability,
                                        dragStartValue + (int) (dy / 2.0f + 0.5f));
            break;
        case Drag::editorRatchet:
            dragPreview = gc::clamp (gc::core::kMinRatchet, gc::core::kMaxRatchet,
                                        dragStartValue + (int) (dy / 12.0f + 0.5f));
            break;
        case Drag::editorLength:
            // Story 21: the non-linear LEN axis (2 px per percent inside one
            // 16th, 8 px per whole 16th above it up to one bar; story 30: 8 px
            // per whole beat above one bar, NATURAL one notch past the cap).
            // Epic-1 retro A7 (F6): a drag inside the start notch preserves the
            // exact persisted value.
            dragPreview = lengthAfterDrag (dragStartValue, (int) dy);
            break;
        case Drag::settingsLength:
            dragPreview = gc::clamp (gc::core::kMinPatternLength, gc::core::kMaxPatternLength,
                                        dragStartValue + (int) (dy / 4.0f + 0.5f));
            break;
        case Drag::settingsSwing:
            dragPreview = gc::clamp (gc::core::kMinSwingPercent, gc::core::kMaxSwingPercent,
                                        dragStartValue + (int) (dy / 2.0f + 0.5f));
            break;
        case Drag::settingsCountIn:
            // Story 10: a deliberate slow drag for the 0..2 bar range.
            dragPreview = gc::clamp (gc::core::kMinCountInBars, gc::core::kMaxCountInBars,
                                        dragStartValue + (int) (dy / 16.0f + 0.5f));
            break;
        case Drag::settingsStrength:
            dragPreview = gc::clamp (gc::core::kMinQuantiseStrength, gc::core::kMaxQuantiseStrength,
                                        dragStartValue + (int) (dy / 2.0f + 0.5f));
            break;
        case Drag::noteLane:
            // Story 12: the selected note record's velocity (the lane's value).
            dragPreview = gc::clamp (gc::core::kMinStepVelocity, gc::core::kMaxVelocity,
                                        dragStartValue + (int) (dy + 0.5f));
            break;
        case Drag::noteMove:
            // Story 12: the record's NOTE (the cell's vertical drag — up
            // raises the key over the mapped range, 1 semitone per 8 px).
            dragPreview = gc::clamp (noteKeyBase, gc::core::kMaxNote,
                                        dragStartValue + (int) (dy / 8.0f + 0.5f));
            break;
        case Drag::noteScroll:
            // Story 19: the note axis's touch scroll — the content follows the
            // finger (up reveals lower notes), through the ONE clamped path.
            scrollNoteAxisTo (dragStartValue + (int) dy);
            break;
        case Drag::pan:
        {
            // Story 9a: the header drag moves the window by whole columns
            // (leftward drag reveals later columns). UI-transient: no command.
            const int deltaCols = (int) std::floor ((dragStart.getX() - event.position.getX())
                                                        / (float) gc::maxOf (1, geometry.colWidth()) + 0.5f);
            recomputeGeometry (dragStartValue + deltaCols);
            break;
        }
        case Drag::none:
            break;
    }
    repaint();
}

void Sequencer::mouseUp (const juce::MouseEvent& event)
{
    if (pinchGuard.pointerUp (event.source.getIndex()))
    {
        pendingTap.valid = false;
        pendingStepper.valid = false;
        drag = Drag::none;
        dragPreview = 0;
        repaint();
        return;
    }
    if (presetCard != PresetCard::closed)
        return;
    // Story 30 QA: the LEN stepper fires on release inside the same cell and
    // within the tap slop; a drag away or a pinch cancelled it on the way.
    if (pendingStepper.valid)
    {
        const auto stepper = pendingStepper;
        pendingStepper.valid = false;
        const auto cell = stepper.direction < 0 ? geometry.lengthMinusCell() : geometry.lengthPlusCell();
        if (cell.contains (event.position.toInt())
            && event.position.getDistanceFrom (stepper.start) <= Geometry::tapSlopPx)
        {
            const int next = stepper.direction < 0 ? ladderDown (pattern.length) : ladderUp (pattern.length);
            if (next != pattern.length)
                listener.sequencerLengthSet (next);
        }
    }
    // Story 9a: the deferred empty-slot tap fires here, on release, and only
    // when the pointer stayed inside the slop.
    if (pendingTap.valid)
    {
        const auto tap = pendingTap;
        pendingTap.valid = false;
        if (event.position.getDistanceFrom (tap.start) <= Geometry::tapSlopPx)
            listener.sequencerCellTapped (tap.bank, tap.row, tap.step);
    }
    const Drag kind = drag;
    if (kind == Drag::none)
        return;
    // One command per gesture: commit the drag's final value on release —
    // and only when it differs from the stored one (an unchanged drag is a
    // no-op, never a command — the identity refusal stays a backstop).
    mouseDrag (event);   // the last position may not have produced a drag event
    // Story 21: a tap (no travel past the slop) on LEN toggles natural <->
    // the last non-natural length. This is the one-touch way back to a full
    // sample; a real drag still commits its own value below.
    if (kind == Drag::editorLength
        && event.position.getDistanceFrom (dragStart) <= Geometry::tapSlopPx)
    {
        const auto* step = dragTargetNote == gc::core::kNoteUnset
                               ? findStep (bank, selectedRow, selectedStep)
                               : findNoteRecord (bank, selectedRow, selectedStep, dragTargetNote);
        drag = Drag::none;
        dragPreview = 0;
        if (step != nullptr)
        {
            // Natural (0) is the toggle's own target, so it passes unclamped;
            // only a non-natural length is held inside the percent bounds.
            const int target = step->length == gc::core::kStepLengthNatural ? lengthAnchor
                                                                           : gc::core::kStepLengthNatural;
            const int clamped = target == gc::core::kStepLengthNatural
                                    ? gc::core::kStepLengthNatural
                                    : gc::clamp (gc::core::kMinStepLengthPercent,
                                                    gc::core::kMaxStepLengthPercent, target);
            if (clamped != step->length)
                listener.sequencerStepEdited (bank, selectedRow, selectedStep, (int) StepField::length, clamped,
                                              step->note);
        }
        repaint();
        return;
    }
    const int value = dragPreview;
    drag = Drag::none;
    dragPreview = 0;

    const auto* laneTarget = kind == Drag::lane ? findStep (bank, dragTargetPad, dragTargetStep) : nullptr;
    // Story 21 fix: resolve the edited record by its note identity (the drum
    // sentinel or the melodic row's selected note) - the same identity the
    // command carries - so a melodic record's field edit reaches the core
    // note-qualified instead of refusing the note mismatch.
    const auto* edited = kind >= Drag::editorVelocity && kind <= Drag::editorLength
                             ? (dragTargetNote == gc::core::kNoteUnset
                                    ? findStep (bank, selectedRow, selectedStep)
                                    : findNoteRecord (bank, selectedRow, selectedStep, dragTargetNote))
                             : nullptr;

    switch (kind)
    {
        case Drag::lane:
            if (laneTarget != nullptr && value != laneTarget->velocity)
                listener.sequencerLaneCommitted (bank, dragTargetPad, dragTargetStep, value);
            break;
        case Drag::editorVelocity:
            if (edited != nullptr && value != edited->velocity)
                listener.sequencerStepEdited (bank, selectedRow, selectedStep, (int) StepField::velocity, value,
                                              dragTargetNote);
            break;
        case Drag::editorProbability:
            if (edited != nullptr && value != edited->probability)
                listener.sequencerStepEdited (bank, selectedRow, selectedStep, (int) StepField::probability, value,
                                              dragTargetNote);
            break;
        case Drag::editorRatchet:
            if (edited != nullptr && value != edited->ratchet)
                listener.sequencerStepEdited (bank, selectedRow, selectedStep, (int) StepField::ratchet, value,
                                              dragTargetNote);
            break;
        case Drag::editorLength:
            if (edited != nullptr && value != edited->length)
                listener.sequencerStepEdited (bank, selectedRow, selectedStep, (int) StepField::length, value,
                                              dragTargetNote);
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
        case Drag::noteLane:
            // Story 12: ONE note-qualified command per gesture; an unchanged
            // re-drag commits nothing (the story-7 rule, note-qualified).
            if (value != dragStartValue)
                listener.sequencerNoteLaneCommitted (bank, dragTargetPad, dragTargetStep, dragTargetNote, value);
            break;
        case Drag::noteMove:
            // Story 12: the record's note MOVE — the identity + the target
            // note (an unchanged drag commits nothing).
            if (value != dragStartValue)
            {
                // Story 24: follow the move only when the target key is free. An
                // occupied key is refused by the shell (no command), so the
                // selection stays on the source note.
                // Story 28.3 (Epic 1 retro A14): a refusal names its reason in
                // the transport strip's message slot (see noteMoveRefusal); a
                // successful move or any selection/bank change clears it.
                const bool targetFree = findNoteRecord (bank, dragTargetPad, dragTargetStep, value) == nullptr;
                listener.sequencerNoteMoved (bank, dragTargetPad, dragTargetStep, dragTargetNote, value);
                if (targetFree)
                {
                    selectedNote_ = value;
                    noteMoveRefusal_.clear();
                }
                else
                {
                    noteMoveRefusal_ = gc::String ("note move refused: note ") + gc::String (value)
                                       + " already holds a note at step " + gc::String (dragTargetStep + 1);
                }
            }
            break;
        case Drag::pan:
            // Story 9a: the pan already happened in mouseDrag; releasing ends
            // the gesture without a listener call (UI-transient).
            break;
        case Drag::noteScroll:
            // Story 19: the scroll already happened in mouseDrag; no command.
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

// Story 21: the ONE LEN axis mapping (see the header). Up is always longer:
// 1..100 % at 2 px per percent, then whole 16ths at 8 px each up to one bar
// (1600 %), then whole beats at 8 px each up to the cap (6400 %), with NATURAL
// as the last notch above the cap (424 px end to end). A full-up drag always
// reaches "FULL", and a short drag near the bottom stays inside one 16th where
// the useful range is.
namespace
{
constexpr int kLengthAxisPercentPx = 2;                              // px per 1 % inside one 16th
constexpr int kLengthAxisSixteenthPx = 8;                            // px per whole 16th above it
constexpr int kLengthAxisBeatPx = kLengthAxisSixteenthPx;            // story 30: px per whole beat above one bar
constexpr int kLengthAxisPercentEnd = 100 * kLengthAxisPercentPx;    // 200 px at one 16th
constexpr int kLengthAxisOneBarPercent = 100 * gc::core::kDefaultPatternLength;   // 1600 % = one bar
constexpr int kLengthAxisSixteenthNotches = kLengthAxisOneBarPercent / 100;       // 16
constexpr int kLengthAxisOneBar = kLengthAxisPercentEnd
                                   + (kLengthAxisSixteenthNotches - 1) * kLengthAxisSixteenthPx;   // 320 px
constexpr int kLengthAxisBeatPercent = 100 * gc::core::kSixteenthsPerBeat;        // 400 % = one beat
constexpr int kLengthAxisBeatNotches = (gc::core::kMaxStepLengthPercent - kLengthAxisOneBarPercent)
                                       / kLengthAxisBeatPercent;   // 12 notches above one bar
constexpr int kLengthAxisNatural = kLengthAxisOneBar
                                   + kLengthAxisBeatNotches * kLengthAxisBeatPx
                                   + kLengthAxisBeatPx;         // 424 px: the notch above the cap
} // namespace

int Sequencer::lengthDragAxis (int lengthValue) noexcept
{
    if (lengthValue <= gc::core::kStepLengthNatural)
        return kLengthAxisNatural;
    if (lengthValue <= 100)
        return lengthValue * kLengthAxisPercentPx;
    if (lengthValue <= kLengthAxisOneBarPercent)
    {
        const int sixteenths = gc::clamp (1, kLengthAxisSixteenthNotches, lengthValue / 100);
        return kLengthAxisPercentEnd + (sixteenths - 1) * kLengthAxisSixteenthPx;
    }
    const int beats = gc::clamp (0, kLengthAxisBeatNotches,
                                    (lengthValue - kLengthAxisOneBarPercent) / kLengthAxisBeatPercent);
    return kLengthAxisOneBar + beats * kLengthAxisBeatPx;
}

int Sequencer::lengthFromDragAxis (int axisPx) noexcept
{
    if (axisPx >= kLengthAxisNatural)
        return gc::core::kStepLengthNatural;
    if (axisPx <= kLengthAxisPercentEnd)
    {
        const int percent = gc::maxOf (gc::core::kMinStepLengthPercent,
                                        (axisPx + kLengthAxisPercentPx / 2) / kLengthAxisPercentPx);
        return gc::minOf (100, percent);
    }
    if (axisPx < kLengthAxisOneBar)
    {
        const int sixteenths = gc::clamp (1, kLengthAxisSixteenthNotches,
                                             1 + (axisPx - kLengthAxisPercentEnd) / kLengthAxisSixteenthPx);
        return sixteenths * 100;
    }
    const int beats = gc::clamp (0, kLengthAxisBeatNotches,
                                    (axisPx - kLengthAxisOneBar) / kLengthAxisBeatPx);
    return gc::minOf (gc::core::kMaxStepLengthPercent,
                       kLengthAxisOneBarPercent + beats * kLengthAxisBeatPercent);
}

int Sequencer::lengthAfterDrag (int lengthValue, int deltaPx) noexcept
{
    // Epic-1 retro A7 (F6): a persisted length > 100 sits at a whole-16th axis
    // notch; a drag that does not leave that notch must keep the exact value
    // (a recorded 233 / 570 / 1796), and only a move to a different notch
    // commits the axis' quantised value.
    const int startAxis = lengthDragAxis (lengthValue);
    const int startQuantised = lengthFromDragAxis (startAxis);
    const int quantised = lengthFromDragAxis (startAxis + deltaPx);
    if (quantised == startQuantised)
        return lengthValue;
    return quantised;
}

int Sequencer::ladderUp (int length) noexcept
{
    for (const int step : gc::core::kPatternLengthLadder)
        if (step > length)
            return step;
    return length;
}

int Sequencer::ladderDown (int length) noexcept
{
    int result = length;
    for (const int step : gc::core::kPatternLengthLadder)
        if (step < length)
            result = step;
    return result;
}

//==============================================================================
// Story 12: the note axis's scroll — VERTICAL only (the §5 rule); the wheel
// moves the mapped range's visible window through the ONE scroll path
// (scrollNoteAxisTo's clamp).
//==============================================================================
void Sequencer::mouseWheelMove (const juce::MouseEvent& event, const juce::MouseWheelDetails& wheel)
{
    if (presetCard != PresetCard::closed)
        return;
    // Story 9a: a horizontal wheel (or Shift+wheel) pans a zoomed grid. The
    // remainder accumulates fractional smooth-wheel deltas so a slow swipe is
    // never lost.
    if (geometry.zoomed() && (wheel.deltaX != 0.0f || event.mods.isShiftDown()))
    {
        const float delta = wheel.deltaX != 0.0f ? wheel.deltaX : wheel.deltaY;
        panWheelRemainder += -delta;   // a leftward swipe reveals later columns
        const int whole = (int) panWheelRemainder;
        if (whole != 0)
        {
            panWheelRemainder -= (float) whole;
            panColumns (geometry.firstCol + whole);
        }
        return;
    }
    if (! rowMelodic)
        return;
    scrollNoteAxisTo (noteScrollY + (int) (-wheel.deltaY * 240.0f));
}

//==============================================================================
// Story 9a: pinch zoom (JUCE synthesises a two-finger pinch as mouseMagnify on
// Android and a trackpad pinch on Windows). One anchoring rule: the column
// under the pinch stays under it.
//==============================================================================
void Sequencer::mouseMagnify (const juce::MouseEvent& event, float scaleFactor)
{
    // Story 9a: a pinch cancels a pending empty-slot tap (the first finger of
    // a pinch must never program a step). Story 20: the modal card ignores it.
    // QA: a pinch also wins over an armed drag / stepper press (cancels it -
    // the value commits nothing instead of landing at the pinch's end point).
    pendingTap.valid = false;
    if (presetCard != PresetCard::closed || ! std::isfinite (scaleFactor) || scaleFactor <= 0.0f)
        return;
    pendingStepper.valid = false;
    drag = Drag::none;
    dragPreview = 0;
    applyZoomAt (event.position.getX(), zoom * scaleFactor);
}

void Sequencer::visibilityChanged()
{
    // A hidden pane never keeps a half-finished pointer gesture or pinch
    // bookkeeping alive (a missed touch-up would otherwise swallow every
    // later single-finger tap).
    if (! isVisible())
    {
        pinchGuard.reset();
        pendingTap.valid = false;
        pendingStepper.valid = false;
        drag = Drag::none;
        dragPreview = 0;
    }
}

void Sequencer::setZoomFactor (float newZoom)
{
    // Centre-anchored (the tests' and a future shell's one programmatic path).
    const int fitWidth = gc::maxOf (0, getWidth() - 12 - Geometry::nameCellW);
    applyZoomAt ((float) geometry.gridLeft() + (float) fitWidth * 0.5f, newZoom);
}

void Sequencer::panColumns (int firstColIn)
{
    if (recomputeGeometry (firstColIn))
        repaint();
}

//==============================================================================
// Story 20: the preset chooser (a Sequencer-internal modal card, the
// LibraryPane overlay precedent). The component renders the shell's feeds and
// hands exactly one gesture over; it never reads the library or builds steps.
//==============================================================================
juce::Rectangle<int> Sequencer::presetCardBounds() const
{
    return getLocalBounds().reduced (8);
}

juce::Rectangle<int> Sequencer::presetFamilyCell (int index) const
{
    const auto area = presetCardBounds();
    return { area.getX(), area.getY() + 52 + index * 52, area.getWidth(), 52 };
}

juce::Rectangle<int> Sequencer::presetChipCell (int index) const
{
    const auto area = presetCardBounds();
    const int perRow = area.getWidth() < 620 ? 3 : 6;
    const int w = gc::maxOf (44, (area.getWidth() - (perRow - 1) * 4) / perRow);
    return { area.getX() + (index % perRow) * (w + 4), area.getY() + 52 + (index / perRow) * 56, w, 52 };
}

juce::Rectangle<int> Sequencer::presetBackCell() const
{
    const auto area = presetCardBounds();
    return { area.getX(), area.getY(), 96, 52 };
}

juce::Rectangle<int> Sequencer::presetCloseCell() const
{
    const auto area = presetCardBounds();
    return { area.getRight() - 96, area.getY(), 96, 52 };
}

juce::Rectangle<int> Sequencer::presetConfirmCell() const
{
    const auto area = presetCardBounds();
    return { area.getX(), area.getBottom() - 52, 140, 52 };
}

juce::Rectangle<int> Sequencer::presetCancelCell() const
{
    const auto area = presetCardBounds();
    return { area.getRight() - 140, area.getBottom() - 52, 140, 52 };
}

// Story 39: the pattern-file cells. The two entry rows sit under the family
// rows in the first card (44 px high, the touch floor); the save card's name
// row holds the text field and DONE/CANCEL; the load card lists stored names
// with EXPORT/IMPORT in its bottom row.
juce::Rectangle<int> Sequencer::patternSaveRowCell() const
{
    const auto area = presetCardBounds();
    const int y = area.getY() + 52 + gc::core::seq::kStepPresetFamilyCount * 52 + 8;
    return { area.getX() + 8, y, area.getWidth() - 16, 44 };
}

juce::Rectangle<int> Sequencer::patternLoadRowCell() const
{
    auto row = patternSaveRowCell();
    row.setY (row.getBottom() + 4);
    return row;
}

juce::Rectangle<int> Sequencer::patternNameFieldCell() const
{
    const auto area = presetCardBounds();
    auto inner = juce::Rectangle<int> { area.getX(), area.getY() + 52, area.getWidth(), 52 }.reduced (4);
    inner.removeFromRight (72);
    inner.removeFromRight (4);
    inner.removeFromRight (72);
    inner.removeFromRight (4);
    return inner;
}

juce::Rectangle<int> Sequencer::patternSaveDoneCell() const
{
    const auto area = presetCardBounds();
    const auto row = juce::Rectangle<int> { area.getX(), area.getY() + 52, area.getWidth(), 52 }.reduced (4);
    return { row.getRight() - 72 - 4 - 72, row.getY(), 72, row.getHeight() };
}

juce::Rectangle<int> Sequencer::patternSaveCancelCell() const
{
    const auto area = presetCardBounds();
    const auto row = juce::Rectangle<int> { area.getX(), area.getY() + 52, area.getWidth(), 52 }.reduced (4);
    return { row.getRight() - 72, row.getY(), 72, row.getHeight() };
}

juce::Rectangle<int> Sequencer::patternListRowCell (int index) const
{
    const auto area = presetCardBounds();
    return { area.getX() + 8, area.getY() + 52 + 4 + index * 48, area.getWidth() - 16, 44 };
}

juce::Rectangle<int> Sequencer::patternExportCell() const
{
    const auto area = presetCardBounds();
    const auto row = juce::Rectangle<int> { area.getX() + 8, area.getBottom() - 48, area.getWidth() - 16, 44 };
    return row.withWidth ((row.getWidth() - 4) / 2);
}

juce::Rectangle<int> Sequencer::patternImportCell() const
{
    auto cell = patternExportCell();
    cell.setX (cell.getRight() + 4);
    cell.setWidth (presetCardBounds().getWidth() - 16 - 4 - cell.getWidth());
    return cell;
}

bool Sequencer::isValidPatternName (const gc::String& name, gc::String& outReason)
{
    // One rule with the core format (story 39): letters, digits, '-' or '_',
    // 1..32 ASCII characters.
    return gc::core::project::PatternFile::isValidPatternFileName (name, outReason);
}

gc::String Sequencer::nextDefaultPatternName (const gc::StringArray& existing)
{
    for (int index = 1;; ++index)
    {
        const gc::String candidate = "Pattern-" + gc::String (index);
        bool used = false;
        for (const auto& other : existing)
            if (other.equalsIgnoreCase (candidate))
            {
                used = true;
                break;
            }
        if (! used)
            return candidate;
    }
}

namespace
{
[[nodiscard]] int presetCountInFamily (gc::core::seq::StepPresetFamily family)
{
    int n = 0;
    for (const auto& preset : gc::core::seq::kStepPresets)
        n += preset.family == family ? 1 : 0;
    return n;
}

[[nodiscard]] int presetIdAtInFamily (gc::core::seq::StepPresetFamily family, int index)
{
    int seen = 0;
    for (const auto& preset : gc::core::seq::kStepPresets)
        if (preset.family == family && seen++ == index)
            return preset.id;
    return -1;
}

[[nodiscard]] gc::String familyLabel (gc::core::seq::StepPresetFamily family)
{
    switch (family)
    {
        case gc::core::seq::StepPresetFamily::drumAndBass: return "Drum & Bass";
        case gc::core::seq::StepPresetFamily::house:       return "House";
        case gc::core::seq::StepPresetFamily::hardstyle:   return "Hardstyle";
    }
    return "?";
}
} // namespace

gc::String Sequencer::presetStatusText() const
{
    if (presetResult.outcome == PresetResult::Outcome::saved)
        return "Saved " + (presetResult.patternName.isNotEmpty() ? presetResult.patternName
                                                                : gc::String ("pattern"));
    if (presetResult.outcome == PresetResult::Outcome::applied)
    {
        if (presetResult.patternName.isNotEmpty())
            return "Loaded " + presetResult.patternName;
        const auto* preset = gc::core::seq::stepPresetById (presetResult.presetId);
        return gc::String ("Applied ") + (preset != nullptr ? gc::String (preset->label) : gc::String ("preset"));
    }
    if (presetResult.outcome == PresetResult::Outcome::exported)
        return "Exported " + (presetResult.patternName.isNotEmpty() ? presetResult.patternName
                                                                   : gc::String ("pattern"));
    if (presetResult.outcome == PresetResult::Outcome::refused)
    {
        if (presetResult.patternName.isNotEmpty())
            return presetResult.saving ? "Not saved" : "Not loaded";
        if (presetResult.saving)
            return "Not saved";
        return "Not applied";
    }
    if (presetResult.outcome == PresetResult::Outcome::unchanged)
    {
        if (presetResult.patternName.isNotEmpty())
            return "Already matches " + presetResult.patternName;
        const auto* preset = gc::core::seq::stepPresetById (presetResult.presetId);
        return gc::String ("Already matches ") + (preset != nullptr ? gc::String (preset->label) : gc::String ("this preset"));
    }
    if (! presetKit.available)
        return "Bank " + gc::String (getBank()) + ": no kit data";
    return gc::String ((presetKit.padForRole[0] >= 0 ? 1 : 0)
                         + (presetKit.padForRole[1] >= 0 ? 1 : 0)
                         + (presetKit.padForRole[2] >= 0 ? 1 : 0)
                         + (presetKit.padForRole[3] >= 0 ? 1 : 0)
                         + (presetKit.padForRole[4] >= 0 ? 1 : 0)
                         + (presetKit.padForRole[5] >= 0 ? 1 : 0)
                         + (presetKit.padForRole[6] >= 0 ? 1 : 0))
           + " of 7 roles mapped";
}

gc::String Sequencer::presetMissingRoles() const
{
    std::vector<int> roles;
    if (presetResult.outcome != PresetResult::Outcome::none && ! presetResult.unmatchedRoleIds.empty())
        roles = presetResult.unmatchedRoleIds;
    else
        for (int r = 0; r < gc::core::seq::kStepPresetRoleCount; ++r)
            if (presetKit.padForRole[(std::size_t) r] < 0)
                roles.push_back (r);

    gc::String joined;
    for (std::size_t i = 0; i < roles.size(); ++i)
        joined << (i > 0 ? ", " : "") << gc::core::seq::stepPresetRoleName ((gc::core::seq::StepPresetRole) roles[i]);
    return joined;
}

gc::String Sequencer::patternConfirmSummaryText() const
{
    if (confirmKind == ConfirmKind::patternSaveOverwrite)
        return gc::String ("Replace the stored pattern file '") + pendingPatternName
               + "' with bank " + gc::String (getBank()) + "'s pattern.";
    if (confirmKind == ConfirmKind::patternLoad)
    {
        int bankRecords = 0;
        for (const auto& step : pattern.steps)
            if (step.bank == getBank())
                ++bankRecords;
        return pendingPatternName + ": " + gc::String (pendingPatternSteps) + " step(s) replace "
               + gc::String (bankRecords) + " record(s).";
    }
    return {};
}

gc::String Sequencer::presetConfirmSummaryText() const
{
    if (confirmKind == ConfirmKind::patternSaveOverwrite || confirmKind == ConfirmKind::patternLoad)
        return patternConfirmSummaryText();

    const auto* preset = gc::core::seq::stepPresetById (presetPending);
    int bankRecords = 0;
    for (const auto& step : pattern.steps)
        if (step.bank == getBank() && step.note == gc::core::kNoteUnset)
            ++bankRecords;

    gc::core::seq::RoleMapping mapping;
    mapping.pad = presetKit.padForRole;

    gc::String text = (preset != nullptr ? gc::String (preset->label) : gc::String ("preset")) + ": ";
    if (preset == nullptr)
        return text + "0 step(s) replace " + gc::String (bankRecords) + " record(s).";

    const int built = gc::core::seq::builtStepCount (*preset, mapping);
    text << gc::String (built) << " step(s) replace " << gc::String (bankRecords) << " record(s)";
    std::array<bool, gc::core::seq::kStepPresetRoleCount> used {};
    for (int i = 0; i < (int) preset->stepCount; ++i)
        used[(std::size_t) preset->steps[(std::size_t) i].role] = true;
    int silent = 0;
    for (int r = 0; r < gc::core::seq::kStepPresetRoleCount; ++r)
        if (used[(std::size_t) r] && mapping.pad[(std::size_t) r] < 0)
            ++silent;
    if (silent > 0)
        text << ", " << gc::String (silent) << " role(s) silent";
    return text + ".";
}

void Sequencer::emitPendingPreset()
{
    if (presetPending < 0)
        return;
    listener.sequencerPresetChosen (getBank(), presetPending);
    setPresetCardStage (PresetCard::subgenres);
    presetResult = {};
    repaint();
}

// Story 39: the pattern chooser's transitions (one home for the stage change,
// the name field and the confirm/emit bookkeeping).
void Sequencer::openPatternSave()
{
    confirmKind = ConfirmKind::preset;
    selectedPatternName.clear();
    pendingPatternName.clear();
    patternSaveRefusal_.clear();
    patternNameField.setColour (juce::TextEditor::outlineColourId, juce::Colour (Pad::rowStripe));
    patternNameField.setText (toolkitText (nextDefaultPatternName (patternFileNames)), false);
    setPresetCardStage (PresetCard::patternSave);
    patternNameField.setBounds (patternNameFieldCell());
    patternNameField.grabKeyboardFocus();
    patternNameField.selectAll();
}

void Sequencer::commitPatternSave()
{
    const gc::String name = fromToolkitText (patternNameField.getText()).trim();
    gc::String reason;
    if (! isValidPatternName (name, reason))
    {
        patternSaveRefusal_ = reason;
        patternNameField.setColour (juce::TextEditor::outlineColourId, juce::Colour (Pad::dangerRefusal));
        repaint();
        return;
    }
    patternSaveRefusal_.clear();
    patternNameField.setColour (juce::TextEditor::outlineColourId, juce::Colour (Pad::rowStripe));
    // Story 34/39: names are unique ignoring case - compare case-insensitively
    // and reuse the canonical stored name so the overwrite lands on that one
    // file (never a second case-variant file on Android).
    gc::String existingName;
    for (const auto& existing : patternFileNames)
        if (existing.equalsIgnoreCase (name))
        {
            existingName = existing;
            break;
        }
    if (existingName.isNotEmpty())
    {
        // Story 39 D39-c: an existing name is overwritten only after the
        // danger-token confirmation (the same OVERWRITE/CANCEL card).
        pendingPatternName = existingName;
        confirmKind = ConfirmKind::patternSaveOverwrite;
        confirmReturnCard = PresetCard::patternSave;
        setPresetCardStage (PresetCard::confirm);
        return;
    }
    emitPatternSave (name);
}

void Sequencer::emitPatternSave (const gc::String& name)
{
    // Clear BEFORE the synchronous listener: the shell pushes its result card
    // (Saved / Not saved) inside the callback; clearing after wiped it.
    presetResult = {};
    confirmKind = ConfirmKind::preset;
    setPresetCardStage (PresetCard::families);
    listener.sequencerPatternSaveRequested (name);
    repaint();
}

void Sequencer::emitPatternLoad (const gc::String& name)
{
    presetResult = {};
    confirmKind = ConfirmKind::preset;
    setPresetCardStage (PresetCard::patternLoad);
    listener.sequencerPatternLoadChosen (name);
    repaint();
}

int Sequencer::patternListLimit (bool withStatus) const
{
    return patternExportCell().getY() - (withStatus ? 52 : 56);
}

void Sequencer::handlePresetCardPress (juce::Point<int> position)
{
    if (presetCloseCell().contains (position))
    {
        setPresetCardStage (PresetCard::closed);
        presetPending = -1;
        confirmKind = ConfirmKind::preset;
        presetResult = {};
        repaint();
        return;
    }

    if (presetCard == PresetCard::families)
    {
        if (patternSaveRowCell().contains (position))
        {
            openPatternSave();
            return;
        }
        if (patternLoadRowCell().contains (position))
        {
            confirmKind = ConfirmKind::preset;
            setPresetCardStage (PresetCard::patternLoad);
            return;
        }
        for (int i = 0; i < gc::core::seq::kStepPresetFamilyCount; ++i)
            if (presetFamilyCell (i).contains (position))
            {
                presetFamily_ = (gc::core::seq::StepPresetFamily) i;
                confirmKind = ConfirmKind::preset;
                setPresetCardStage (PresetCard::subgenres);
                presetPending = -1;
                repaint();
                return;
            }
        return;
    }

    if (presetCard == PresetCard::patternSave)
    {
        if (patternSaveDoneCell().contains (position))
        {
            commitPatternSave();
            return;
        }
        if (patternSaveCancelCell().contains (position))
        {
            confirmKind = ConfirmKind::preset;
            setPresetCardStage (PresetCard::families);
            return;
        }
        return;
    }

    if (presetCard == PresetCard::patternLoad)
    {
        if (presetBackCell().contains (position))
        {
            confirmKind = ConfirmKind::preset;
            setPresetCardStage (PresetCard::families);
            return;
        }
        if (patternExportCell().contains (position))
        {
            if (selectedPatternName.isNotEmpty())
                listener.sequencerPatternExportRequested (selectedPatternName);
            else
            {
                // Never a silent no-op: the status block says why nothing left.
                presetResult = {};
                presetResult.outcome = PresetResult::Outcome::refused;
                presetResult.presetId = -1;
                presetResult.bank = getBank();
                presetResult.saving = true;
                presetResult.reason = "select a stored pattern to export first";
                repaint();
            }
            return;
        }
        if (patternImportCell().contains (position))
        {
            listener.sequencerPatternImportRequested();
            return;
        }
        const int areaBottom = patternListLimit (presetResult.outcome != PresetResult::Outcome::none);
        for (int i = 0; i < patternFileNames.size(); ++i)
        {
            const auto row = patternListRowCell (i);
            if (row.getY() + row.getHeight() > areaBottom)
                break;
            if (row.contains (position))
            {
                const gc::String name = patternFileNames[i];
                selectedPatternName = name;
                // Story 39 D39-d: the same question a preset asks - the shell
                // answers through planPatternFile; a match emits straight
                // through (the result reports Already matches, no command),
                // otherwise the overwrite confirmation names the step count.
                if (listener.sequencerPatternAlreadyMatches (name))
                {
                    emitPatternLoad (name);
                }
                else
                {
                    const int stepCount = listener.sequencerPatternStepCount (name);
                    if (stepCount < 0)
                    {
                        // Unreadable/corrupt file: skip the bogus "0 step(s)"
                        // prompt - the load path shows the read refusal instead.
                        emitPatternLoad (name);
                    }
                    else
                    {
                        pendingPatternName = name;
                        pendingPatternSteps = stepCount;
                        confirmKind = ConfirmKind::patternLoad;
                        confirmReturnCard = PresetCard::patternLoad;
                        setPresetCardStage (PresetCard::confirm);
                    }
                }
                repaint();
                return;
            }
        }
        return;
    }

    if (presetCard == PresetCard::confirm)
    {
        if (presetConfirmCell().contains (position))
        {
            if (confirmKind == ConfirmKind::patternSaveOverwrite)
                emitPatternSave (pendingPatternName);
            else if (confirmKind == ConfirmKind::patternLoad)
                emitPatternLoad (pendingPatternName);
            else
                emitPendingPreset();
            return;
        }
        if (presetCancelCell().contains (position))
        {
            const auto back = confirmKind == ConfirmKind::preset ? PresetCard::subgenres : confirmReturnCard;
            confirmKind = ConfirmKind::preset;
            setPresetCardStage (back);
            repaint();
            return;
        }
        return;
    }

    // subgenres
    if (presetBackCell().contains (position))
    {
        setPresetCardStage (PresetCard::families);
        repaint();
        return;
    }
    const int count = presetCountInFamily (presetFamily_);
    for (int i = 0; i < count; ++i)
        if (presetChipCell (i).contains (position))
        {
            const int id = presetIdAtInFamily (presetFamily_, i);
            if (id < 0)
                return;
            presetPending = id;
            bool targetHasSteps = false;
            for (const auto& step : pattern.steps)
                if (step.bank == getBank() && step.note == gc::core::kNoteUnset)
                {
                    targetHasSteps = true;
                    break;
                }
            // Story 20: the shell's identity answer gates the prompt — a preset
            // that already equals the bank's state is emitted straight through
            // and comes back as "Already matches" (no prompt, no command).
            if (targetHasSteps && ! listener.sequencerPresetAlreadyMatches (getBank(), id))
            {
                confirmKind = ConfirmKind::preset;
                confirmReturnCard = PresetCard::subgenres;
                setPresetCardStage (PresetCard::confirm);
            }
            else
                emitPendingPreset();
            repaint();
            return;
        }
}

void Sequencer::paintPresetStatusBlock (juce::Graphics& g, int x, int y, int width) const
{
    g.setColour (juce::Colour (presetResult.outcome == PresetResult::Outcome::refused ? Pad::dangerRefusal
                                                                                        : Pad::detailText));
    g.setFont (monoFont (12.0f));
    g.drawFittedText (toolkitText (presetStatusText()), { x, y, width, 26 },
                      juce::Justification::centredLeft, 1, 0.8f);
    gc::String second;
    if (presetResult.outcome == PresetResult::Outcome::refused
        || presetResult.outcome == PresetResult::Outcome::unchanged)
    {
        second = presetResult.reason;
        // The shell prefixes its refusal reason for the log ("pattern not
        // saved: ..."): the card already says Not saved / Not loaded, so the
        // second line carries the detail alone.
        if (second.startsWith ("pattern not saved: "))
            second = second.fromFirstOccurrenceOf ("pattern not saved: ", false, false);
        else if (second.startsWith ("pattern not loaded: "))
            second = second.fromFirstOccurrenceOf ("pattern not loaded: ", false, false);
    }
    else if (presetResult.outcome == PresetResult::Outcome::saved)
        second = presetResult.reason.isNotEmpty() ? presetResult.reason
                                                  : gc::String (presetResult.stepCount) + " step(s) saved";
    else if (presetResult.outcome == PresetResult::Outcome::exported)
        second = presetResult.reason;
    else if (presetResult.outcome == PresetResult::Outcome::applied)
    {
        if (presetResult.patternName.isNotEmpty())
            second = gc::String (presetResult.stepCount) + " step(s) loaded";
        else
            second = gc::String (presetResult.stepCount) + " steps - silent: " + presetMissingRoles();
    }
    else
        second = presetMissingRoles().isNotEmpty() ? "Missing: " + presetMissingRoles()
                                                   : gc::String ("All roles mapped");
    g.drawFittedText (toolkitText (second), { x, y + 24, width, 26 },
                      juce::Justification::centredLeft, 1, 0.8f);
}

void Sequencer::paintPresetCard (juce::Graphics& g) const
{
    if (presetCard == PresetCard::closed)
        return;

    const auto area = presetCardBounds();
    g.setColour (juce::Colour (Pad::padMutedOverlay));
    g.fillAll();
    g.setColour (juce::Colour (Pad::background));
    g.fillRect (area);
    g.setColour (juce::Colour (Pad::detailText));
    g.drawRect (area, 2);

    auto drawCell = [&] (juce::Rectangle<int> cell, const gc::String& text, bool active)
    {
        g.setColour (juce::Colour (active ? Pad::buttonActive : Pad::buttonIdle));
        g.fillRect (cell.reduced (2));
        g.setColour (juce::Colour (Pad::text));
        g.setFont (monoFont (13.0f));
        g.drawFittedText (toolkitText (text), cell.reduced (8, 4), juce::Justification::centred, 1, 0.8f);
    };

    g.saveState();
    g.reduceClipRegion (area);
    drawCell (presetCloseCell(), "CLOSE", false);
    const bool showStatus = presetResult.outcome != PresetResult::Outcome::none;

    if (presetCard == PresetCard::families)
    {
        g.setColour (juce::Colour (Pad::text));
        g.setFont (monoFont (15.0f));
        g.drawFittedText (toolkitText ("PRESETS"), { area.getX() + 12, area.getY(), area.getWidth() - 120, 52 },
                          juce::Justification::centredLeft, 1, 0.8f);
        for (int i = 0; i < gc::core::seq::kStepPresetFamilyCount; ++i)
        {
            const auto family = (gc::core::seq::StepPresetFamily) i;
            drawCell (presetFamilyCell (i),
                      familyLabel (family) + " (" + gc::String (presetCountInFamily (family)) + ")", false);
        }
        drawCell (patternSaveRowCell(), "SAVE FILE", false);
        drawCell (patternLoadRowCell(), "LOAD FILE", false);
        if (showStatus)
            paintPresetStatusBlock (g, area.getX() + 8, patternLoadRowCell().getBottom() + 8, area.getWidth() - 16);
    }
    else if (presetCard == PresetCard::subgenres)
    {
        drawCell (presetBackCell(), "BACK", false);
        g.setColour (juce::Colour (Pad::text));
        g.setFont (monoFont (15.0f));
        g.drawFittedText (toolkitText (familyLabel (presetFamily_)),
                          { area.getX() + 108, area.getY(), area.getWidth() - 216, 52 },
                          juce::Justification::centred, 1, 0.8f);

        const int count = presetCountInFamily (presetFamily_);
        for (int i = 0; i < count; ++i)
        {
            const int id = presetIdAtInFamily (presetFamily_, i);
            const auto* preset = gc::core::seq::stepPresetById (id);
            drawCell (presetChipCell (i), preset != nullptr ? gc::String (preset->subgenre) : gc::String ("?"),
                      id == presetPending);
        }

        const int perRow = area.getWidth() < 620 ? 3 : 6;
        const int rows = (count + perRow - 1) / perRow;
        paintPresetStatusBlock (g, area.getX() + 8, area.getY() + 52 + rows * 56, area.getWidth() - 16);
    }
    else if (presetCard == PresetCard::patternSave)
    {
        g.setColour (juce::Colour (Pad::text));
        g.setFont (monoFont (15.0f));
        g.drawFittedText (toolkitText ("SAVE FILE"), { area.getX() + 12, area.getY(), area.getWidth() - 120, 52 },
                          juce::Justification::centredLeft, 1, 0.8f);
        drawCell (patternSaveDoneCell(), "DONE", false);
        drawCell (patternSaveCancelCell(), "CANCEL", false);
        if (patternSaveRefusal_.isNotEmpty())
        {
            g.setColour (juce::Colour (Pad::dangerRefusal));
            g.setFont (monoFont (12.0f));
            g.drawFittedText (toolkitText (patternSaveRefusal_),
                              { area.getX() + 12, patternNameFieldCell().getBottom() + 8, area.getWidth() - 24, 26 },
                              juce::Justification::centredLeft, 1, 0.8f);
        }
        if (showStatus)
            paintPresetStatusBlock (g, area.getX() + 8, patternNameFieldCell().getBottom() + 34,
                                    area.getWidth() - 16);
    }
    else if (presetCard == PresetCard::patternLoad)
    {
        drawCell (presetBackCell(), "BACK", false);
        g.setColour (juce::Colour (Pad::text));
        g.setFont (monoFont (15.0f));
        g.drawFittedText (toolkitText ("LOAD FILE"), { area.getX() + 108, area.getY(), area.getWidth() - 216, 52 },
                          juce::Justification::centred, 1, 0.8f);
        const int listLimit = patternListLimit (presetResult.outcome != PresetResult::Outcome::none);
        for (int i = 0; i < patternFileNames.size(); ++i)
        {
            const auto row = patternListRowCell (i);
            if (row.getBottom() > listLimit)
                break;
            drawCell (row, patternFileNames[i], patternFileNames[i] == selectedPatternName);
        }
        if (patternFileNames.isEmpty())
        {
            g.setColour (juce::Colour (Pad::detailText));
            g.setFont (monoFont (12.0f));
            g.drawFittedText (toolkitText ("no saved patterns"), { area.getX() + 12, area.getY() + 60, area.getWidth() - 24, 26 },
                              juce::Justification::centredLeft, 1, 0.8f);
        }
        if (showStatus)
            paintPresetStatusBlock (g, area.getX() + 8, patternExportCell().getY() - 52, area.getWidth() - 16);
        drawCell (patternExportCell(), "EXPORT", false);
        drawCell (patternImportCell(), "IMPORT", false);
    }
    else // confirm
    {
        g.setColour (juce::Colour (Pad::dangerRefusal));
        g.setFont (monoFont (15.0f));
        const gc::String title =
            confirmKind == ConfirmKind::patternSaveOverwrite
                ? gc::String ("OVERWRITE ") + pendingPatternName + "?"
                : gc::String ("OVERWRITE BANK ") + gc::String (getBank()) + "?";
        g.drawFittedText (toolkitText (title), { area.getX() + 12, area.getY(), area.getWidth() - 24, 52 },
                          juce::Justification::centredLeft, 1, 0.8f);
        g.setColour (juce::Colour (Pad::text));
        g.setFont (monoFont (12.0f));
        const gc::String summary = presetConfirmSummaryText();
        g.drawFittedText (toolkitText (summary), { area.getX() + 12, area.getY() + 52, area.getWidth() - 24, 80 },
                          juce::Justification::centredLeft, 2, 0.8f);
        drawCell (presetConfirmCell(), "OVERWRITE", true);
        drawCell (presetCancelCell(), "CANCEL", false);
    }
    g.restoreState();
}

void Sequencer::applyZoomAt (float focalX, float newZoom)
{
    const int left = geometry.gridLeft();
    const int gridRight = left + gc::maxOf (0, getWidth() - 12 - Geometry::nameCellW);
    const int x = gc::clamp (left, gc::maxOf (left, gridRight - 1), (int) focalX);
    const int focalCol = gc::clamp (geometry.firstCol,
                                       gc::maxOf (geometry.firstCol, pattern.length - 1),
                                       geometry.firstCol + (x - left) / gc::maxOf (1, geometry.colWidthPx));
    const float clamped = Geometry::clampedZoom (getWidth(), pattern.length, newZoom);
    const int newW = Geometry::columnWidthFor (getWidth(), pattern.length, clamped);
    if (newW == geometry.colWidthPx)
        return;   // no layout change: nothing moves, nothing repaints

    const int fitWidth = gc::maxOf (0, getWidth() - 12 - Geometry::nameCellW);
    int newFirst = 0;
    if (fitWidth / newW < pattern.length)
    {
        // Column focalCol contains x after the zoom exactly when firstCol is
        // the smallest integer >= focalCol - v (v = the focal x in the new
        // column width) — no ±1 column drift on integer widths.
        const double v = ((double) x - (double) left) / (double) newW;
        newFirst = (int) std::ceil ((double) focalCol - v);
    }
    zoom = clamped;
    recomputeGeometry (newFirst);
    repaint();
}
} // namespace gc::ui

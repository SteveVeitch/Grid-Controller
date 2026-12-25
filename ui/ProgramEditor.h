#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

#include "Constants.h"
#include "engine/Telemetry.h"
#include "ui/AssignPane.h"

namespace gc::ui
{
//==============================================================================
// CAP-6's program editor (story 7): the selected pad's drum program, in the
// shared ui/ tree (no shell fork, AD-1). It renders one pad's program and
// hands EVERY gesture to its shell listener — the editor issues nothing
// itself (the UI is a client of the core):
//
//   * up to four layer rows: level / pan / tune / filter type / cutoff /
//     resonance / attack / decay / sustain / release cells (vertical drag =
//     the AD-10 gesture: non-undoable previews while dragging, ONE undoable
//     command on release), each row's choke/mute membership cells (the
//     persisted 0..8 values authored through the SAME preview/commit path),
//     and a remove cell;
//   * add/remove layer via the shared AssignPane picker (no second picker);
//   * the velocity-band strip: per-layer band rows ARE the band-edge editing
//     surface (drag the low/high edges — previews during the drag, one commit
//     on release; the low<=high invariant is enforced at the COMMIT, an
//     inverted intermediate previews nothing and the drag restores the
//     pre-state), and tapping a band row still auditions at its midpoint
//     through the one ingress port;
//   * the mute-group ACTIVITY chips: ENGINE state (AD-24) with a commanded
//     overlay derivation, exactly like the pad grid's mute mode;
//   * the master output chip: display only — story 13 owns routing, and the
//     loader/command refuse any non-master value.
//
// Selection (which pad) is UI-transient: the shells feed the selected pad's
// program copy; the editor never touches the doc.
//==============================================================================
class ProgramEditor final : public juce::Component
                            , private AssignPane::Listener
{
public:
    // The ProgramEditor's parameter ids — the SAME indices project::isLayerFieldInRange
    // validates (the one shared per-field rule) and the engine's preview path
    // switches on. Story 12: the melodic card's fields join the same numbering
    // (the shared filter/env card edits the PROGRAM-level fields once for all
    // zones; the zone rows edit the zone fields).
    enum Param : int
    {
        level = 0, pan, tune, filterType, cutoffStep, resonance,
        attack, decay, sustain, release,
        chokeGroup, muteGroup,
        bandLow, bandHigh,
        sharedFilter = 14, sharedCutoff, sharedRes,
        sharedAttack, sharedDecay, sharedSustain, sharedRelease,
        zoneKeyLow = 21, zoneKeyHigh, zoneBandLow, zoneBandHigh, zoneTune,
        zoneLoopStart, zoneLoopEnd,
        paramCount
    };

    // The live gesture's kind (the drag param disambiguates the band edges;
    // the kind routes the release). Story 12: the key-zone strip's edge drags
    // and the source card's loop-handle drags are the zone-row twins.
    enum class GestureKind { none, value, band, membership, keyRange, loopRange };

    class Listener
    {
    public:
        virtual ~Listener() = default;

        // A drag's intermediate value (non-undoable preview, AD-10).
        virtual void programEditorParamPreview (int layer, int paramId, int value) = 0;
        // The gesture's ONE undoable command (AD-10) — the shell builds the
        // SetPadProgramCommand from its doc mirror.
        virtual void programEditorParamCommit (int layer, int paramId, int value) = 0;
        // An inverted drag released: the live preview is cancelled (the
        // editor's display restores its fed pre-state).
        virtual void programEditorPreviewCancelled() = 0;
        // Band-edge commit: the two edges as they now stand (the shell builds
        // the command with the full program).
        virtual void programEditorBandCommit (int layer, int low, int high) = 0;
        // The band audition: ONE ingress hit at the band midpoint (no doc
        // mutation — the story-8 velocity capture does not exist yet).
        virtual void programEditorAudition (int layer, int velocity) = 0;
        // Add a layer with the documented defaults naming the chosen sample.
        virtual void programEditorAddLayerChosen (const juce::String& hashHex) = 0;
        // Remove one layer (the last one leaves the pad unassigned — the same
        // command).
        virtual void programEditorRemoveLayer (int layer) = 0;
        // Mute-group ACTIVITY (engine state, explicit target end-state).
        virtual void programEditorMuteGroupSet (int group, bool active) = 0;

        // Story 12 (the melodic card): the zone twins. `zone` is the zone row
        // index; the shell builds the SetPadProgramCommand over the whole
        // melodic program (one undoable command per gesture, AD-10).
        virtual void programEditorAddZoneChosen (const juce::String& hashHex) = 0;
        virtual void programEditorRemoveZone (int zone) = 0;
        // The key-zone strip's edge release: the two key edges as they stand
        // (the low<=high invariant is the COMMIT's rule — an inverted release
        // restores the fed state through programEditorPreviewCancelled).
        virtual void programEditorKeyRangeCommit (int zone, int low, int high) = 0;
        // The key audition: ONE note-qualified ingress hit at the zone's
        // middle key (the strip's tap — the zone sounds as recorded there).
        virtual void programEditorKeyAudition (int zone, int note) = 0;
        // The source card's loop-handle release: the two stored-rate positions
        // as they stand (loopEnd 0 = no loop — dragging both handles to the
        // left edge clears the loop; the start<=end invariant is the COMMIT's).
        virtual void programEditorLoopCommit (int zone, int loopStart, int loopEnd) = 0;

        // Story 13 (D5): the program card's Out selector — the routed
        // outputTrackId (kNoTrackId = master, or a doc track id). ONE
        // SetPadProgramCommand per change; the Mixer strip's routing row
        // commits the same command (the two surfaces, one home).
        virtual void programEditorOutputCommit (std::int64_t trackId) = 0;
    // Story 12 authoring gap: an explicit drum<->melodic conversion (ONE
    // undoable SetPadProgramCommand). The chip is the kind's visible truth;
    // the shell collapses the payload (first layer -> one full-range zone, or
    // first zone -> one layer) so the program stays valid.
    virtual void programEditorKindToggle() {}
    };

    // One layer's persisted values + its display name (the index's — AD-26).
    struct LayerSummary
    {
        juce::String hashHex;
        juce::String name;
        int values[28] {};   // indexed by Param (the story-12 ids included)
    };

    // The selected pad's program copy (the shell's mirror, fed every tick).
    // Story 12: the melodic kind's zones + the shared filter/env values ride
    // the same summary (kind discriminates which vector is the payload).
    struct PadSummary
    {
        int bank = 0;
        int pad = 0;
        std::int64_t outputTrackId = gc::core::kNoTrackId;
        int kind = gc::core::kPadProgramKindDrum;
        std::vector<LayerSummary> layers;
        std::vector<LayerSummary> zones;
        int sharedValues[7] {};   // indexed sharedFilter..sharedRelease (14..20)
        // Story 13 (D5): the Out selector's feed — Master plus the doc's
        // tracks (id + name pairs, doc order).
        std::vector<std::int64_t> trackIds;
        std::vector<juce::String> trackNames;

        [[nodiscard]] int sharedValue (int paramId) const
        {
            return sharedValues[juce::jlimit (0, 6, paramId - (int) sharedFilter)];
        }
    };

    //==========================================================================
    // Layout geometry, computed once per resize — shared with the headless
    // tests (the same pattern the pad grid's GridGeometry established: if the
    // layout changes, both sides change together and the tests say so).
    //
    // Story 12: the melodic card's geometry joins the same struct — the zone
    // rows (the layer-row shape), the KEY-Zone strip (the band-strip pattern
    // over a 0..127 key axis), the shared filter/env card and the source card
    // (waveform + loop handles). The drum surface is unchanged when kind =
    // drum (the melodic methods are only consulted for a melodic summary).
    //==========================================================================
    struct Geometry
    {
        static constexpr int headerH = 44;      // ≥ 44 dp
        static constexpr int rowH = 52;         // layer rows clear 44 dp
        static constexpr int bandRowH = 26;
        static constexpr int bandAxisH = 20;
        static constexpr int keyRowH = 26;      // the key-zone strip's per-zone row
        static constexpr int keyAxisH = 20;
        static constexpr int sharedRowH = 52;   // the shared filter/env card clears 44 dp
        static constexpr int sourceWaveH = 56;  // the source card's waveform
        static constexpr int sourceLoopH = 44;  // the loop-handle strip clears 44 dp (the story-12 §5 pin)
        static constexpr int muteRowH = 48;     // the ACTIVITY chips clear 44 dp
        static constexpr int addRowH = 44;
        static constexpr int gap = 4;
        static constexpr int nameCellW = 160;   // the layer's sample name
        static constexpr int rightCellsW = 200; // choke + mute + remove
        static constexpr int edgeGrabPx = 10;   // a band-edge drag grabs within this many px of the edge
        // Story 32.2 (Epic 2 W3, D32-b): below 646 px the six value cells no
        // longer fit beside the name and right cells, so a row becomes three
        // 44 px lines (name + CHOKE/MUTE/remove, then two value lines). 646 px
        // is the narrowest width where the expanded row fits six 44 px cells.
        static constexpr int compactMaxWidth = 646;
        static constexpr int rowCompactH = 44;

        int width = 0;
        int height = 0;
        int paramCellW = 0;
        int layerCount = 0;
        int zoneCount = 0;
        bool compact = false;

        [[nodiscard]] static Geometry compute (int widthIn, int heightIn, int layers, int zones = 0)
        {
            Geometry g;
            g.width = widthIn;
            g.height = heightIn;
            g.layerCount = layers;
            g.zoneCount = zones;
            g.compact = widthIn < compactMaxWidth;
            // Six value-cell columns share the middle region (the name cell
            // and the choke/mute/remove cells are fixed).
            const int middle = widthIn - 12 - nameCellW - rightCellsW;
            g.paramCellW = juce::jmax (36, (middle - 5 * 2) / 6);
            return g;
        }

        // The row area height: one 52 px row expanded, three 44 px lines compact.
        [[nodiscard]] int rowHeight() const
        {
            return compact ? (3 * rowCompactH + 2 * gap) : rowH;
        }

        // One 44 px line inside a compact row area (line 0..2).
        [[nodiscard]] juce::Rectangle<int> rowLine (const juce::Rectangle<int>& area, int line) const
        {
            return { area.getX(), area.getY() + line * (rowCompactH + gap), area.getWidth(), rowCompactH };
        }

        [[nodiscard]] juce::Rectangle<int> header() const
        {
            return { 6, 0, width - 12, headerH };
        }

        // The kind chip (left of the Out chip): the DRUM/MELODIC truth and the
        // one explicit conversion gesture (story 12's authoring gap).
        [[nodiscard]] juce::Rectangle<int> kindCell() const
        {
            auto h = header();
            h.removeFromRight (110);   // the Out chip
            return h.removeFromRight (96).reduced (4, 6);
        }

        [[nodiscard]] juce::Rectangle<int> rowArea (int layer) const
        {
            const int top = headerH + gap + layer * (rowHeight() + gap);
            return { 6, top, width - 12, rowHeight() };
        }

        [[nodiscard]] juce::Rectangle<int> nameCell (int layer) const
        {
            if (compact)
            {
                const auto line = rowLine (rowArea (layer), 0);
                const int nameW = line.getWidth() - (60 + 60 + 56) - 3 * gap;
                return { line.getX(), line.getY(), nameW, line.getHeight() };
            }
            return rowArea (layer).removeFromLeft (nameCellW).reduced (2, 2);
        }

        // The ten value cells: level..resonance across the row's upper half,
        // attack..release across the lower half (6 + 4 columns). Compact: the
        // upper six on line two, the lower four on line three.
        [[nodiscard]] juce::Rectangle<int> paramCell (int layer, int param) const
        {
            const bool upper = param <= (int) resonance;
            const int column = upper ? param : param - (int) attack;
            if (compact)
            {
                const auto line = rowLine (rowArea (layer), upper ? 1 : 2);
                const int count = upper ? 6 : 4;
                const int cellW = juce::jmax (44, (line.getWidth() - (count - 1) * gap) / count);
                return { line.getX() + column * (cellW + gap), line.getY(), cellW, line.getHeight() };
            }
            auto row = rowArea (layer);
            row.removeFromLeft (nameCellW);
            const int half = rowH / 2 - 2;
            auto cell = upper ? row.removeFromTop (half) : row.removeFromBottom (half);
            for (int i = 0; i < column; ++i)
                cell.translate (paramCellW + 2, 0);
            cell.setWidth (paramCellW);
            // At the compact threshold (646 px) the cell is exactly 44 px wide:
            // keep that width so the expanded minimum clears the 44 px target
            // (the wider rects keep the story-32 spike's reduced shape).
            return cell.reduced (paramCellW >= 46 ? 1 : 0, 1);
        }

        [[nodiscard]] juce::Rectangle<int> chokeCell (int layer) const
        {
            if (compact)
            {
                const auto line = rowLine (rowArea (layer), 0);
                return { line.getRight() - 56 - gap - 60 - gap - 60, line.getY(), 60, line.getHeight() };
            }
            auto row = rowArea (layer);
            return row.removeFromRight (rightCellsW).removeFromLeft (60).reduced (2, 2);
        }

        [[nodiscard]] juce::Rectangle<int> muteCell (int layer) const
        {
            if (compact)
            {
                const auto line = rowLine (rowArea (layer), 0);
                return { line.getRight() - 56 - gap - 60, line.getY(), 60, line.getHeight() };
            }
            auto row = rowArea (layer);
            // The SECOND column of the right region — distinct from the choke
            // cell (the same removeFromRight/left chain would overlap them).
            return row.removeFromRight (rightCellsW).removeFromLeft (124).removeFromRight (60).reduced (2, 2);
        }

        [[nodiscard]] juce::Rectangle<int> removeCell (int layer) const
        {
            if (compact)
            {
                const auto line = rowLine (rowArea (layer), 0);
                return { line.getRight() - 56, line.getY(), 56, line.getHeight() };
            }
            return rowArea (layer).removeFromRight (56).reduced (4, 4);
        }

        [[nodiscard]] juce::Rectangle<int> addRow() const
        {
            // Lay the drum rows out by the ACTUAL layer count (the same rule
            // the zones took in story 19): reserving four slots put the add
            // row, the band strip and the chips below hundreds of px of blank
            // space in the compact three-line layout.
            const int top = headerH + gap + layerCount * (rowHeight() + gap);
            return { 6, top, width - 12, addRowH };
        }

        [[nodiscard]] juce::Rectangle<int> bandStrip() const
        {
            const int top = addRow().getBottom() + gap;
            return { 6, top, width - 12, layerCount * bandRowH + bandAxisH };
        }

        // One band row: the strip area minus the axis, split per layer. Trim
        // past the earlier rows FIRST, then take this layer's row — the other
        // order takes the top row and trims it empty for every layer after 0.
        [[nodiscard]] juce::Rectangle<int> bandRow (int layer) const
        {
            auto strip = bandStrip();
            return strip.removeFromTop (layerCount * bandRowH)
                        .withTrimmedTop (layer * bandRowH)
                        .removeFromTop (bandRowH)
                        .reduced (2, 1);
        }

        // The velocity axis: 1..127 mapped across the strip's width (the axis
        // is global; the row only matters to the caller's y layout).
        [[nodiscard]] int velocityToX (int layer, int velocity) const
        {
            juce::ignoreUnused (layer);
            const auto strip = bandStrip();
            const float fraction = (float) (velocity - 1) / 126.0f;
            return (int) (strip.getX() + fraction * (float) strip.getWidth());
        }

        [[nodiscard]] int xToVelocity (int layer, int x) const
        {
            juce::ignoreUnused (layer);
            const auto strip = bandStrip();
            const float fraction = (float) (x - strip.getX()) / (float) strip.getWidth();
            return juce::jlimit (gc::core::kMinBandVelocity, gc::core::kMaxBandVelocity,
                                 1 + (int) (fraction * 126.0f + 0.5f));
        }

        [[nodiscard]] juce::Rectangle<int> muteActivityRow() const
        {
            const int top = bandStrip().getBottom() + gap;
            return { 6, top, width - 12, muteRowH };
        }

        // The 8 ACTIVITY chips, equal width, ≥ 44 px tall.
        [[nodiscard]] juce::Rectangle<int> muteChip (int group) const
        {
            auto row = muteActivityRow();
            const int chipW = juce::jmax (44, (row.getWidth() - (gc::core::kMuteGroups - 1) * gap) / gc::core::kMuteGroups);
            auto chip = row.removeFromLeft (chipW);
            for (int g = 1; g < group; ++g)
            {
                row.removeFromLeft (gap);
                chip = row.removeFromLeft (chipW);
            }
            return chip.reduced (1, 1);
        }

        //======================================================================
        // Story 12: the melodic card's geometry (consulted only for a melodic
        // summary): the zone rows (7 cells + remove), the add-zone row, the
        // KEY-ZONE strip (the 0..127 key axis), the shared filter/env card
        // and the source card (waveform + loop handles).
        //======================================================================
        [[nodiscard]] juce::Rectangle<int> zoneRowArea (int zone) const
        {
            const int top = headerH + gap + zone * (rowHeight() + gap);
            return { 6, top, width - 12, rowHeight() };
        }

        [[nodiscard]] juce::Rectangle<int> zoneNameCell (int zone) const
        {
            if (compact)
            {
                const auto line = rowLine (zoneRowArea (zone), 0);
                return { line.getX(), line.getY(), line.getWidth() - 56 - gap, line.getHeight() };
            }
            return zoneRowArea (zone).removeFromLeft (nameCellW).reduced (2, 2);
        }

        // The seven zone cells: keyLow/keyHigh, bandLow/bandHigh (the upper
        // half), tune + the loop pair (the lower half). Compact: the four
        // key/band cells on line two, tune + the loop pair on line three.
        [[nodiscard]] juce::Rectangle<int> zoneValueCell (int zone, int param) const
        {
            const bool upper = param <= (int) zoneBandHigh;
            const int column = upper ? param - (int) zoneKeyLow : param - (int) zoneTune;
            if (compact)
            {
                const auto line = rowLine (zoneRowArea (zone), upper ? 1 : 2);
                const int count = upper ? 4 : 3;
                const int cellW = juce::jmax (44, (line.getWidth() - (count - 1) * gap) / count);
                return { line.getX() + column * (cellW + gap), line.getY(), cellW, line.getHeight() };
            }
            auto row = zoneRowArea (zone);
            row.removeFromLeft (nameCellW);
            row.removeFromRight (56);   // the remove cell
            const int half = rowH / 2 - 2;
            const int cellW = juce::jmax (36, (row.getWidth() - 3 * 2) / 4);
            auto cell = upper ? row.removeFromTop (half) : row.removeFromBottom (half);
            for (int i = 0; i < column; ++i)
                cell.translate (cellW + 2, 0);
            cell.setWidth (cellW);
            return cell.reduced (1, 1);
        }

        [[nodiscard]] juce::Rectangle<int> zoneRemoveCell (int zone) const
        {
            if (compact)
            {
                const auto line = rowLine (zoneRowArea (zone), 0);
                return { line.getRight() - 56, line.getY(), 56, line.getHeight() };
            }
            return zoneRowArea (zone).removeFromRight (56).reduced (4, 4);
        }

        [[nodiscard]] juce::Rectangle<int> zoneAddRow() const
        {
            // Story 19 hands-check (2026-12-11): lay the rows out by the ACTUAL
            // zone count, not the 8-row reservation. Reserving the maximum put
            // the key strip, shared card and source card (waveform + loop
            // handles) below a 624 dp Fold7 pane even with one zone - the
            // source card was unreachable. The reserve bought a stable add-row
            // position; a card whose bottom controls cannot be reached buys
            // nothing. (8 zones still exceed the pane: a viewport for that case
            // is ledgered in deferred-work.)
            const int top = headerH + gap + zoneCount * (rowHeight() + gap);
            return { 6, top, width - 12, addRowH };
        }

        [[nodiscard]] juce::Rectangle<int> keyStrip() const
        {
            const int top = zoneAddRow().getBottom() + gap;
            return { 6, top, width - 12, zoneCount * keyRowH + keyAxisH };
        }

        [[nodiscard]] juce::Rectangle<int> keyRow (int zone) const
        {
            auto strip = keyStrip();
            return strip.removeFromTop (zoneCount * keyRowH)
                        .withTrimmedTop (zone * keyRowH)
                        .removeFromTop (keyRowH)
                        .reduced (2, 1);
        }

        // The key axis: 0..127 mapped across the strip's width.
        [[nodiscard]] int keyToX (int key) const
        {
            const auto strip = keyStrip();
            const float fraction = (float) key / 127.0f;
            return (int) ((float) strip.getX() + fraction * (float) strip.getWidth());
        }

        [[nodiscard]] int xToKey (int x) const
        {
            const auto strip = keyStrip();
            const float fraction = (float) (x - strip.getX()) / (float) strip.getWidth();
            return juce::jlimit (gc::core::kMinNote, gc::core::kMaxNote,
                                 (int) ((float) fraction * 127.0f + 0.5f));
        }

        [[nodiscard]] juce::Rectangle<int> sharedCard() const
        {
            const int top = keyStrip().getBottom() + gap;
            return { 6, top, width - 12, compact ? (2 * rowCompactH + gap) : sharedRowH };
        }

        // The seven shared cells across the card (FLT/CUT/RES upper,
        // ATK/DEC/SUS/REL lower). Compact: two lines of four 44 px cells.
        [[nodiscard]] juce::Rectangle<int> sharedCell (int param) const
        {
            const bool upper = param <= (int) sharedRes;
            const int column = upper ? param - (int) sharedFilter : param - (int) sharedAttack;
            if (compact)
            {
                const auto line = rowLine (sharedCard(), upper ? 0 : 1);
                const int cellW = juce::jmax (44, (line.getWidth() - 3 * gap) / 4);
                return { line.getX() + column * (cellW + gap), line.getY(), cellW, line.getHeight() };
            }
            auto row = sharedCard();
            const int half = sharedRowH / 2 - 2;
            const int cellW = juce::jmax (44, (row.getWidth() - 6 * 2) / 4);
            auto cell = upper ? row.removeFromTop (half) : row.removeFromBottom (half);
            for (int i = 0; i < column; ++i)
                cell.translate (cellW + 2, 0);
            cell.setWidth (cellW);
            return cell.reduced (1, 1);
        }

        [[nodiscard]] juce::Rectangle<int> sourceCard() const
        {
            const int top = sharedCard().getBottom() + gap;
            return { 6, top, width - 12, sourceWaveH + gap + sourceLoopH };
        }

        [[nodiscard]] juce::Rectangle<int> sourceWave() const
        {
            return sourceCard().removeFromTop (sourceWaveH);
        }

        [[nodiscard]] juce::Rectangle<int> sourceLoopStrip() const
        {
            return sourceCard().removeFromBottom (sourceLoopH);
        }

        // The loop axis: the selected zone's STORED-RATE sample domain mapped
        // across the strip's width (the handles sit where the peaks' domain
        // puts them — the persisted domain, the editor stays honest).
        [[nodiscard]] int loopToX (std::int64_t sample, std::int64_t domainLength) const
        {
            const auto strip = sourceLoopStrip();
            if (domainLength <= 0)
                return strip.getX();
            const double fraction = juce::jlimit (0.0, 1.0, (double) sample / (double) domainLength);
            return (int) ((float) strip.getX() + (float) fraction * (float) strip.getWidth());
        }

        [[nodiscard]] std::int64_t xToLoop (int x, std::int64_t domainLength) const
        {
            const auto strip = sourceLoopStrip();
            if (domainLength <= 0)
                return 0;
            const double fraction = juce::jlimit (0.0, 1.0, (double) (x - strip.getX()) / (double) strip.getWidth());
            return (std::int64_t) (fraction * (double) domainLength);
        }
    };

    explicit ProgramEditor (Listener& listenerIn)
        : listener (listenerIn),
          picker (*this)
    {
        setOpaque (true);
        addAndMakeVisible (picker);
        picker.setVisible (false);
    }

    //==========================================================================
    // One-home feeds (message thread; guarded repaints).
    //==========================================================================
    void setProgram (const PadSummary& summary)
    {
        if (summary.bank == program.bank && summary.pad == program.pad && summary.outputTrackId == program.outputTrackId
            && summary.trackIds == program.trackIds
            && summary.kind == program.kind
            && summary.layers.size() == program.layers.size()
            && summary.zones.size() == program.zones.size()
            && std::equal (std::begin (summary.sharedValues), std::end (summary.sharedValues), std::begin (program.sharedValues))
            && std::equal (summary.layers.begin(), summary.layers.end(), program.layers.begin(),
                           [] (const LayerSummary& a, const LayerSummary& b)
                           {
                               return a.hashHex == b.hashHex && a.name == b.name
                                   && std::equal (std::begin (a.values), std::end (a.values), std::begin (b.values));
                           })
            && std::equal (summary.zones.begin(), summary.zones.end(), program.zones.begin(),
                           [] (const LayerSummary& a, const LayerSummary& b)
                           {
                               return a.hashHex == b.hashHex && a.name == b.name
                                   && std::equal (std::begin (a.values), std::end (a.values), std::begin (b.values));
                           }))
            return;
        const int oldContentHeight = contentHeight();
        program = summary;
        selectedZone = juce::jlimit (-1, (int) program.zones.size() - 1, selectedZone);
        geometry = Geometry::compute (getWidth(), getHeight(), (int) program.layers.size(), (int) program.zones.size());
        if (contentHeight() != oldContentHeight && onContentHeightChanged != nullptr)
            onContentHeightChanged();
        repaint();
    }

    void setLibraryEntries (const std::vector<AssignPane::Entry>& entries)
    {
        picker.setEntries (entries);
    }

    // Engine state (AD-24): the ACTIVITY chips' display truth.
    void setMuteGroupActivity (const gc::core::engine::MuteGroupMask& mask)
    {
        if (mask == activityMask)
            return;
        activityMask = mask;
        repaint();
    }

    // UI-transient: the marker velocity of the selected pad's last hit or
    // audition — the band strip's marker, showing a band gap visually.
    void setMarkerVelocity (int velocity)
    {
        if (markerVelocity == velocity)
            return;
        markerVelocity = velocity;
        repaint();
    }

    // Story 12 (UI-transient): the SELECTED ZONE's peaks — the source card's
    // waveform + the loop handles' domain (the pool entry's stored-rate
    // domain the doc's loop points live in). Empty = no peaks fed (the card
    // renders its frame and the honest "no peaks" state).
    void setSourceWaveform (const std::vector<float>& peaks, std::int64_t domainLengthSamples)
    {
        if (waveform == peaks && waveDomainLength == domainLengthSamples)
            return;
        waveform = peaks;
        waveDomainLength = domainLengthSamples;
        repaint();
    }

    // The drag's live value mirrors the shell's preview (the fed program copy
    // is authoritative; the drag's own value paints the cell).
    [[nodiscard]] int draggedValue (int layer, int param) const
    {
        if (dragging && dragLayer == layer && dragParam == (Param) param)
            return dragValue;
        if (layer < 0 || layer >= (int) program.layers.size())
            return 0;
        return program.layers[(std::size_t) layer].values[param];
    }

    [[nodiscard]] int layerCount() const noexcept { return (int) program.layers.size(); }
    [[nodiscard]] const Geometry& editorGeometry() const noexcept { return geometry; }

    // Story 32.1 (Epic 2 W3, D32-a): the full content height the host's
    // vertical viewport sizes to. Melodic: the zone rows, add row, key strip,
    // shared card and source card (362 / 526 / 608 / 690 for 1 / 3 / 4 / 5
    // zones); drum: the mute-activity row's bottom.
    // Story 32 QA: the host viewport's visible area in the editor's own
    // coordinates; the shared picker is sized to this visible rectangle so its
    // caption and CANCEL stay on screen when the card is scrolled.
    void setVisibleArea (juce::Rectangle<int> areaInEditor)
    {
        pickerVisibleArea = areaInEditor;
        layoutPicker();
    }

    [[nodiscard]] int contentHeight() const
    {
        if (isMelodic())
            return geometry.sourceCard().getBottom();   // one geometry authority (no duplicated formula)
        return juce::jmax (1, geometry.muteActivityRow().getBottom());
    }

    // The host refits its viewport when the content height changes (the feed
    // switches pad/layer count). Fired only on a real change.
    std::function<void()> onContentHeightChanged;

    // Story 32 spike: the cell rects a row paints, read from the ONE geometry
    // the paint and hit-test paths use (the headless measurement seam).
    struct CellRects
    {
        juce::Rectangle<int> name, choke, mute, remove;
        juce::Rectangle<int> value[10];
    };
    [[nodiscard]] CellRects layerCellRects (int layer) const
    {
        CellRects r;
        r.name = geometry.nameCell (layer);
        r.choke = geometry.chokeCell (layer);
        r.mute = geometry.muteCell (layer);
        r.remove = geometry.removeCell (layer);
        for (int p = 0; p < 10; ++p)
            r.value[p] = geometry.paramCell (layer, p);
        return r;
    }
    [[nodiscard]] CellRects zoneCellRects (int zone) const
    {
        CellRects r;
        r.name = geometry.zoneNameCell (zone);
        r.remove = geometry.zoneRemoveCell (zone);
        for (int p = (int) zoneKeyLow; p <= (int) zoneLoopEnd; ++p)
            r.value[p - (int) zoneKeyLow] = geometry.zoneValueCell (zone, p);
        return r;
    }
    // Story 12: the selected zone row (UI-transient; -1 = none) and the
    // melodic kind truth — the headless tests pin the surfaces.
    [[nodiscard]] int selectedZoneIndex() const noexcept { return selectedZone; }
    [[nodiscard]] bool isMelodic() const noexcept { return program.kind == gc::core::kPadProgramKindMelodic; }

    //==========================================================================
    // juce::Component
    //==========================================================================
    void paint (juce::Graphics& g) override;
    void resized() override;

private:
    // Story 12: the melodic card's paint (the kind's branch — the drum
    // surface is the body of paint()).
    void paintMelodic (juce::Graphics& g);

public:
    void mouseDown (const juce::MouseEvent& event) override
    {
        if (! event.mods.isLeftButtonDown())
            return;
        const auto position = event.position.toInt();

        // Story 12 authoring gap: the kind chip conversion (ONE command).
        if (geometry.kindCell().contains (position))
        {
            listener.programEditorKindToggle();
            return;
        }

        // Story 13 (D5): the Out selector chip (the header's right cell —
        // BOTH cards' headers paint it). A tap cycles Master → the doc's
        // tracks → Master and commits the ONE SetPadProgramCommand.
        {
            const auto chip = geometry.header().removeFromRight (110).reduced (4, 6);
            if (chip.contains (position))
            {
                // The next entry after the current one in (Master, tracks...)
                // order; an empty list cycles Master→Master (the refusal text
                // is the chip's own label — routing requires a track, D1).
                std::int64_t next = gc::core::kNoTrackId;
                if (! program.trackIds.empty())
                {
                    int currentIndex = -1;
                    if (program.outputTrackId != gc::core::kNoTrackId)
                        for (std::size_t i = 0; i < program.trackIds.size(); ++i)
                            if (program.trackIds[i] == program.outputTrackId)
                            {
                                currentIndex = (int) i;
                                break;
                            }
                    const int nextIndex = currentIndex + 1;
                    next = nextIndex < (int) program.trackIds.size()
                               ? program.trackIds[(std::size_t) nextIndex]
                               : gc::core::kNoTrackId;
                }
                if (next != program.outputTrackId)
                    listener.programEditorOutputCommit (next);
                repaint();
                return;
            }
        }

        // Story 12: the melodic card handles its own surface (the drum
        // surface below is unchanged when kind = drum).
        if (isMelodic())
        {
            mouseDownMelodic (position);
            return;
        }

        // The mute-group ACTIVITY chips (engine state, commanded overlay).
        for (int group = 1; group <= gc::core::kMuteGroups; ++group)
            if (geometry.muteChip (group).contains (position))
            {
                const bool enable = ! commandedActivity.test (group);
                listener.programEditorMuteGroupSet (group, enable);
                if (enable)
                    commandedActivity.set (group);
                else
                    commandedActivity.clear (group);
                repaint();
                return;
            }

        // The add-layer row (the shared picker) and the remove cells.
        if (geometry.addRow().contains (position) && (int) program.layers.size() < gc::core::kMaxLayersPerPad)
        {
            picker.setCaption ("Add layer bank " + juce::String (program.bank) + " pad " + juce::String (program.pad));
            picker.setVisible (true);
            picker.toFront (false);
            return;
        }
        for (int layer = 0; layer < (int) program.layers.size(); ++layer)
            if (geometry.removeCell (layer).contains (position))
            {
                listener.programEditorRemoveLayer (layer);
                return;
            }

        // The band rows: the band-edge editing surface (drag the low/high
        // edges) with the tap-audition preserved.
        for (int layer = 0; layer < (int) program.layers.size(); ++layer)
            if (geometry.bandRow (layer).contains (position)
                || (geometry.bandStrip().contains (position) && layer == bandLayerAt (position)))
            {
                beginBandGesture (layer, position);
                return;
            }

        // The membership cells: the persisted 0..8 values cycle through the
        // SAME preview/commit path as every other layer parameter — the tap
        // previews the next value at down and commits it on release (one
        // gesture = one command).
        for (int layer = 0; layer < (int) program.layers.size(); ++layer)
        {
            if (geometry.chokeCell (layer).contains (position))
            {
                beginMembershipGesture (layer, chokeGroup, +1, position);
                return;
            }
            if (geometry.muteCell (layer).contains (position))
            {
                beginMembershipGesture (layer, muteGroup, +1, position);
                return;
            }
            if (paramAt (layer, position) != paramCount)
            {
                beginValueGesture (layer, position);
                return;
            }
        }
    }

    void mouseDrag (const juce::MouseEvent& event) override
    {
        if (! dragging)
            return;
        const auto position = event.position.toInt();

        // Story 12: the key-zone strip's edge drags (the zone's keyLow/keyHigh
        // — the band-edge mechanism's twin over the 0..127 key axis; an
        // INVERTED intermediate previews nothing and TRACKS the live position
        // — an out-and-back returns to non-inverted and commits nothing).
        if (dragKind == GestureKind::keyRange)
        {
            if (dragParam != zoneKeyLow && dragParam != zoneKeyHigh)
                return;
            const int key = geometry.xToKey (position.x);
            const int otherEdge = dragParam == zoneKeyLow
                                      ? currentZoneValue (dragLayer, zoneKeyHigh)
                                      : currentZoneValue (dragLayer, zoneKeyLow);
            const bool inverted = dragParam == zoneKeyLow ? key > otherEdge : key < otherEdge;
            dragInverted = inverted;   // tracks the LIVE position (never latches)
            if (! inverted && key != dragValue)
            {
                dragValue = key;
                listener.programEditorParamPreview (dragLayer, (int) dragParam, dragValue);
                repaint();
            }
            dragMoved = true;
            return;
        }

        // Story 12: the source card's loop-handle drags (the persisted
        // stored-rate domain; 0 <= start <= end previews only at non-inverted
        // intermediates — the inverted state tracks the live position).
        if (dragKind == GestureKind::loopRange)
        {
            if (dragParam != zoneLoopStart && dragParam != zoneLoopEnd)
                return;
            const std::int64_t sample = geometry.xToLoop (position.x, waveDomainLength);
            const int sampleInt = (int) juce::jlimit ((std::int64_t) 0,
                                                      juce::jmin (waveDomainLength, (std::int64_t) gc::core::kMaxDecodedSamples),
                                                      sample);
            const int otherEdge = dragParam == zoneLoopStart
                                      ? currentZoneLoop (dragLayer, zoneLoopEnd)
                                      : currentZoneLoop (dragLayer, zoneLoopStart);
            const bool inverted = dragParam == zoneLoopStart ? sampleInt > otherEdge : sampleInt < otherEdge;
            dragInverted = inverted;   // tracks the LIVE position (never latches)
            if (! inverted && sampleInt != dragValue)
            {
                dragValue = sampleInt;
                listener.programEditorParamPreview (dragLayer, (int) dragParam, sampleInt);
                repaint();
            }
            dragMoved = true;
            return;
        }

        if (dragKind == GestureKind::band)
        {
            // The band-edge editing surface: the dragged edge follows the
            // pointer; an INVERTED intermediate previews nothing (the preview
            // is skipped) — the low<=high invariant is enforced at the COMMIT,
            // and an inverted release restores the pre-state.
            if (dragParam != bandLow && dragParam != bandHigh)
                return;   // a plain band tap that moves: still a tap (no edge grabbed)
            const int velocity = geometry.xToVelocity (dragLayer, position.x);
            const int otherEdge = dragParam == bandLow
                                      ? currentBandValue (dragLayer, bandHigh)
                                      : currentBandValue (dragLayer, bandLow);
            const bool inverted = dragParam == bandLow ? velocity > otherEdge : velocity < otherEdge;
            if (! inverted && velocity != dragValue)
            {
                dragValue = velocity;
                dragInverted = false;
                listener.programEditorParamPreview (dragLayer, (int) dragParam, dragValue);
                repaint();
            }
            else if (inverted)
            {
                dragInverted = true;
            }
            dragMoved = true;
            return;
        }

        if (dragKind != GestureKind::value || dragParam == paramCount)
            return;   // membership taps have no drag semantics

        // Value cells: the vertical drag steps the value through its persisted
        // range (the direction: up = more).
        const int step = dragStepFor (dragParam);
        const int delta = (int) (dragStartY - position.y);
        int value = clampFor (dragParam, dragStartValue + delta * step);
        if (value != dragValue)
        {
            dragValue = value;
            listener.programEditorParamPreview (dragLayer, (int) dragParam, dragValue);
            repaint();
        }
        dragMoved = true;
    }

    void mouseUp (const juce::MouseEvent& event) override
    {
        if (! dragging)
            return;
        endDrag (dragKind, dragLayer, dragParam, dragValue, dragMoved, dragInverted, downPosition_);
        juce::ignoreUnused (event);
    }

    // A hide (a tab switch away from the Program pane) mid-drag strands the
    // gesture: no mouseUp ever arrives on a hidden component, the engine's
    // preview slot stays armed and the in-progress edit is lost. Ending the
    // drag here routes the gesture's own completion path — the preview is
    // cleared and an unchanged value commits nothing.
    void visibilityChanged() override
    {
        if (! isVisible() && dragging)
            endDrag (dragKind, dragLayer, dragParam, dragValue, dragMoved, dragInverted, downPosition_);
    }

    // The gesture's completion path (mouseUp and the mid-drag hide both route
    // here): routes the gesture kind's commit/cancel/audition and clears the
    // live-drag state exactly once.
    void endDrag (GestureKind kind, int layer, Param param, int value, bool moved, bool inverted,
                  const juce::Point<int>& downPosition)
    {
        dragging = false;
        dragKind = GestureKind::none;

        switch (kind)
        {
            case GestureKind::membership:
                // One tap = one gesture = one command (previewed at down).
                listener.programEditorParamCommit (layer, (int) param, value);
                return;

            case GestureKind::keyRange:
                // Story 12: the key-range commit — the two edges as they now
                // stand (one command; the low<=high invariant is the COMMIT's
                // rule). An out-and-back drag ends where it started: it
                // commits nothing (the value path's unchanged rule — an
                // identity is not a command). An inverted release restores
                // the fed pre-state; a plain tap auditions the zone at its
                // MIDDLE key.
                if (! moved)
                {
                    listener.programEditorKeyAudition (layer, keyMiddle (layer));
                    return;
                }
                if (inverted)
                {
                    listener.programEditorPreviewCancelled();
                    repaint();
                    return;
                }
                if (value != dragStartValue)
                    listener.programEditorKeyRangeCommit (layer,
                                                          param == zoneKeyLow ? value : currentZoneValue (layer, zoneKeyLow),
                                                          param == zoneKeyHigh ? value : currentZoneValue (layer, zoneKeyHigh));
                return;

            case GestureKind::loopRange:
                // Story 12: the loop-handle commit — the two stored-rate
                // positions as they stand (one command; loopEnd 0 = no loop).
                // An INVERTED release splits by the handle: the OUT handle
                // dragged onto/past the IN handle COLLAPSES the loop to the
                // no-loop sentinel (0, 0) — the ONE validator-legal cleared
                // state (loopStart <= loopEnd) and the one gesture that can
                // reach it; the IN handle dragged past the OUT is ambiguous —
                // the live preview is cancelled and the fed state restores
                // (the band-edge rule). A tap on the strip is nothing (the
                // handles are drag-only — no fake half-presses).
                if (inverted)
                {
                    if (param == zoneLoopEnd)
                    {
                        listener.programEditorLoopCommit (layer, 0, 0);   // the loop CLEAR
                        return;
                    }
                    listener.programEditorPreviewCancelled();
                    repaint();
                    return;
                }
                // An out-and-back drag ends where it started: it commits
                // nothing (the value path's unchanged rule — an identity is
                // not a command).
                if (moved && value != dragStartValue)
                    listener.programEditorLoopCommit (layer,
                                                      param == zoneLoopStart ? value : currentZoneLoop (layer, zoneLoopStart),
                                                      param == zoneLoopEnd ? value : currentZoneLoop (layer, zoneLoopEnd));
                return;

            case GestureKind::band:
                if (inverted || ! moved)
                {
                    // An inverted release restores the pre-state (the live
                    // preview is cancelled); a plain tap still auditions.
                    if (inverted)
                    {
                        listener.programEditorPreviewCancelled();
                        repaint();
                    }
                    if (! moved)
                        auditionBand (layer, downPosition);
                    return;
                }
                // The band commit: the two edges as they now stand (one
                // command; the low<=high invariant is the COMMIT's rule).
                listener.programEditorBandCommit (layer,
                                                  param == bandLow ? value : currentBandValue (layer, bandLow),
                                                  param == bandHigh ? value : currentBandValue (layer, bandHigh));
                return;

            case GestureKind::value:
                // A drag that ends where it started commits nothing: the shell
                // would build a before == after command the stack refuses
                // ("a no-op is not a command") — every aborted drag would log
                // a visible error. The unchanged value is not a command.
                if (moved && value != dragStartValue)
                {
                    // The gesture's ONE undoable command carries the final value.
                    listener.programEditorParamCommit (layer, (int) param, value);
                }
                // A plain tap without drag does nothing (the band rows
                // audition; the value cells are drag-only — no fake
                // half-presses).
                return;

            case GestureKind::none:
            default:
                return;
        }
    }

    void mouseDoubleClick (const juce::MouseEvent& event) override
    {
        juce::ignoreUnused (event);   // no double-click semantics: every gesture is one command
    }

private:
    // Which band row the position is in (−1: outside the rows area).
    [[nodiscard]] int bandLayerAt (const juce::Point<int>& position) const
    {
        auto strip = geometry.bandStrip();
        auto rows = strip.removeFromTop ((int) program.layers.size() * Geometry::bandRowH);
        if (! rows.contains (position))
            return -1;
        const int layer = (position.y - rows.getY()) / Geometry::bandRowH;
        return layer >= 0 && layer < (int) program.layers.size() ? layer : -1;
    }

    // The live gesture's kind (the drag param disambiguates the band edges;
    // the kind routes the release).
    void beginValueGesture (int layer, const juce::Point<int>& position)
    {
        dragging = true;
        dragKind = GestureKind::value;
        dragLayer = layer;
        dragMoved = false;
        dragInverted = false;
        downPosition_ = position;
        // Which cell was it? (The name cell maps to paramCount — nothing
        // draggable; the caller only begins on a value cell.)
        dragParam = paramAt (layer, position);
        if (dragParam == paramCount)
        {
            dragging = false;
            dragKind = GestureKind::none;
            return;
        }
        dragStartY = (float) position.y;
        dragStartValue = currentBandValue (layer, dragParam);
        dragValue = dragStartValue;
    }

    void beginBandGesture (int layer, const juce::Point<int>& position)
    {
        // Edge grab: within edgeGrabPx of the row's low/high edge the drag
        // edits that edge; elsewhere the gesture is a candidate audition.
        const int lowX = geometry.velocityToX (layer, currentBandValue (layer, bandLow));
        const int highX = geometry.velocityToX (layer, currentBandValue (layer, bandHigh));
        dragging = true;
        dragLayer = layer;
        dragMoved = false;
        dragInverted = false;
        downPosition_ = position;
        dragStartY = (float) position.y;
        if (std::abs (position.x - lowX) <= Geometry::edgeGrabPx)
        {
            dragKind = GestureKind::band;
            dragParam = bandLow;
            dragValue = currentBandValue (layer, bandLow);
        }
        else if (std::abs (position.x - highX) <= Geometry::edgeGrabPx)
        {
            dragKind = GestureKind::band;
            dragParam = bandHigh;
            dragValue = currentBandValue (layer, bandHigh);
        }
        else
        {
            dragKind = GestureKind::band;   // a plain tap: auditions on release
            dragParam = paramCount;
            dragValue = currentBandValue (layer, bandLow);
        }
        dragStartValue = dragValue;
    }

    void beginMembershipGesture (int layer, Param param, int direction, const juce::Point<int>& position)
    {
        // The membership selector: the persisted 0..8 value cycles (+direction,
        // wrapping past 8 to 0 = none), previewed immediately so the RT
        // overlay hears it, committed once on release.
        dragging = true;
        dragKind = GestureKind::membership;
        dragLayer = layer;
        dragParam = param;
        dragMoved = false;
        dragInverted = false;
        downPosition_ = position;
        dragStartY = (float) position.y;
        const int current = currentBandValue (layer, param);
        dragStartValue = current;
        dragValue = (current + direction + (gc::core::kChokeGroups + 1)) % (gc::core::kChokeGroups + 1);
        listener.programEditorParamPreview (layer, (int) param, dragValue);
        repaint();
    }

    // The fed program copy's value for one layer/param (the display truth
    // while no drag is live; the bands read the same array).
    [[nodiscard]] int currentBandValue (int layer, Param param) const
    {
        if (layer < 0 || layer >= (int) program.layers.size())
            return 0;
        return program.layers[(std::size_t) layer].values[(int) param];
    }

    [[nodiscard]] static int clampFor (Param param, int value)
    {
        // The persisted range per field — the same ranges project::isLayerFieldInRange
        // enforces (the values here are for display and the commit; the loader
        // and the command remain the one whole-record rule).
        switch (param)
        {
            case level:       return juce::jlimit (gc::core::kMinLevel, gc::core::kMaxLevel, value);
            case pan:         return juce::jlimit (gc::core::kMinPan, gc::core::kMaxPan, value);
            case tune:        return juce::jlimit (gc::core::kMinTune, gc::core::kMaxTune, value);
            case filterType:  return juce::jlimit (0, 2, value);
            case cutoffStep:  return juce::jlimit (gc::core::kMinFilterCutoffStep, gc::core::kMaxFilterCutoffStep, value);
            case resonance:   return juce::jlimit (gc::core::kMinFilterResonance, gc::core::kMaxFilterResonance, value);
            case attack:      return juce::jlimit (gc::core::kMinEnvAttackMs, gc::core::kMaxEnvAttackMs, value);
            case decay:       return juce::jlimit (gc::core::kMinEnvDecayMs, gc::core::kMaxEnvDecayMs, value);
            case sustain:     return juce::jlimit (gc::core::kMinEnvSustain, gc::core::kMaxEnvSustain, value);
            case release:     return juce::jlimit (gc::core::kMinEnvReleaseMs, gc::core::kMaxEnvReleaseMs, value);
            case chokeGroup:  return juce::jlimit (0, gc::core::kChokeGroups, value);
            case muteGroup:   return juce::jlimit (0, gc::core::kMuteGroups, value);
            case bandLow:
            case bandHigh:    return juce::jlimit (gc::core::kMinBandVelocity, gc::core::kMaxBandVelocity, value);
            case sharedFilter:  return juce::jlimit (0, 2, value);
            case sharedCutoff:  return juce::jlimit (gc::core::kMinFilterCutoffStep, gc::core::kMaxFilterCutoffStep, value);
            case sharedRes:     return juce::jlimit (gc::core::kMinFilterResonance, gc::core::kMaxFilterResonance, value);
            case sharedAttack:  return juce::jlimit (gc::core::kMinEnvAttackMs, gc::core::kMaxEnvAttackMs, value);
            case sharedDecay:   return juce::jlimit (gc::core::kMinEnvDecayMs, gc::core::kMaxEnvDecayMs, value);
            case sharedSustain: return juce::jlimit (gc::core::kMinEnvSustain, gc::core::kMaxEnvSustain, value);
            case sharedRelease: return juce::jlimit (gc::core::kMinEnvReleaseMs, gc::core::kMaxEnvReleaseMs, value);
            case zoneKeyLow:
            case zoneKeyHigh:   return juce::jlimit (gc::core::kMinNote, gc::core::kMaxNote, value);
            case zoneBandLow:
            case zoneBandHigh:  return juce::jlimit (gc::core::kMinBandVelocity, gc::core::kMaxBandVelocity, value);
            case zoneTune:      return juce::jlimit (gc::core::kMinTune, gc::core::kMaxTune, value);
            case zoneLoopStart:
            case zoneLoopEnd:   return juce::jlimit (0, (int) gc::core::kMaxDecodedSamples, value);
            default:          return value;
        }
    }

    [[nodiscard]] static int dragStepFor (Param param)
    {
        switch (param)
        {
            case level:      return 4;    // per px: 1000 over 250 px
            case pan:        return 2;
            case tune:       return 1;
            case cutoffStep: return 1;
            case resonance:  return 2;
            case attack:     return 8;
            case decay:      return 8;
            case sustain:    return 2;
            case release:    return 16;
            default:         return 1;
        }
    }

    // Which parameter cell sits under the position (the name cell maps to
    // paramCount — nothing draggable).
    [[nodiscard]] Param paramAt (int layer, const juce::Point<int>& position) const
    {
        for (int p = 0; p < (int) paramCount; ++p)
            if (geometry.paramCell (layer, p).contains (position))
                return (Param) p;
        return paramCount;
    }

    void auditionBand (int layer, const juce::Point<int>& position)
    {
        if (layer < 0 || layer >= (int) program.layers.size())
            return;
        // The row's band midpoint (not the tap position) — "tapping a band
        // auditions at its midpoint through the one ingress port".
        const int low = currentBandValue (layer, bandLow);
        const int high = currentBandValue (layer, bandHigh);
        const int midpoint = (low + high) / 2;
        juce::ignoreUnused (position);
        listener.programEditorAudition (layer, midpoint);
    }

    [[nodiscard]] static juce::String valueText (Param param, int value)
    {
        switch (param)
        {
            case level:
            {
                if (value <= 0)
                    return "-inf";
                const double db = 20.0 * std::log10 ((double) value / 1000.0);
                return juce::String (db, 1) + "dB";
            }
            case pan:
                if (value == 0) return "C";
                return value < 0 ? "L" + juce::String (-value) : "R" + juce::String (value);
            case tune:
                return (value >= 0 ? "+" : "") + juce::String (value) + "st";
            case filterType:  return value == 1 ? "LP" : value == 2 ? "HP" : "off";
            case cutoffStep:
            {
                const float hz = gc::core::kFilterCutoffHz[juce::jlimit (0, gc::core::kMaxFilterCutoffStep, value)];
                return hz >= 1000.0f ? juce::String (hz / 1000.0f, 1) + "k" : juce::String ((int) hz);
            }
            case resonance:   return juce::String (value);
            case attack:      return juce::String (value) + "ms";
            case decay:       return juce::String (value) + "ms";
            case sustain:     return juce::String (value) + "%";
            case release:     return juce::String (value) + "ms";
            case chokeGroup:  return value == 0 ? juce::String ("-") : "C" + juce::String (value);
            case muteGroup:   return value == 0 ? juce::String ("-") : "M" + juce::String (value);
            case bandLow:
            case bandHigh:    return juce::String (value);
            // Story 12: the melodic card's fields (the same mono-number face).
            case sharedFilter:  return value == 1 ? "LP" : value == 2 ? "HP" : "off";
            case sharedCutoff:
            {
                const float hz = gc::core::kFilterCutoffHz[juce::jlimit (0, gc::core::kMaxFilterCutoffStep, value)];
                return hz >= 1000.0f ? juce::String (hz / 1000.0f, 1) + "k" : juce::String ((int) hz);
            }
            case sharedRes:     return juce::String (value);
            case sharedAttack:  return juce::String (value) + "ms";
            case sharedDecay:   return juce::String (value) + "ms";
            case sharedSustain: return juce::String (value) + "%";
            case sharedRelease: return juce::String (value) + "ms";
            case zoneKeyLow:
            case zoneKeyHigh:   return juce::String (value);
            case zoneBandLow:
            case zoneBandHigh:  return juce::String (value);
            case zoneTune:      return (value >= 0 ? "+" : "") + juce::String (value) + "st";
            case zoneLoopStart:
            case zoneLoopEnd:   return value == 0 && param == zoneLoopEnd ? juce::String ("none")
                                                                          : juce::String (value);
            default:          return {};
        }
    }

    // AssignPane::Listener — the shared picker, reused as the layer-sample
    // chooser (no second picker).
    void assignPaneChosen (const juce::String& hashHex) override
    {
        picker.setVisible (false);
        // Story 12: the picker serves BOTH add rows — the caption names which
        // gesture opened it (the add-zone state rides the caption flag).
        if (zoneAddArmed)
        {
            zoneAddArmed = false;
            listener.programEditorAddZoneChosen (hashHex);
        }
        else
            listener.programEditorAddLayerChosen (hashHex);
    }

    void assignPaneCancelled() override
    {
        picker.setVisible (false);
        zoneAddArmed = false;
    }

private:
    //==========================================================================
    // Story 12: the melodic card's gesture surface — the zone rows (the layer
    // row's twin), the key-zone strip's edge drags, the shared card's value
    // drags and the source card's loop handles. Every gesture previews
    // non-undoably and commits exactly ONE command (AD-10); the drums' rows
    // and gestures are untouched (a melodic summary routes here, a drum one
    // to the original surface).
    //==========================================================================
    void mouseDownMelodic (const juce::Point<int>& position)
    {
        // The add-zone row (the shared picker, the add-zone flag armed).
        if (geometry.zoneAddRow().contains (position) && (int) program.zones.size() < gc::core::kMaxInstrumentZones)
        {
            picker.setCaption ("Add zone bank " + juce::String (program.bank) + " pad " + juce::String (program.pad));
            zoneAddArmed = true;
            picker.setVisible (true);
            picker.toFront (false);
            return;
        }
        for (int zone = 0; zone < (int) program.zones.size(); ++zone)
            if (geometry.zoneRemoveCell (zone).contains (position))
            {
                listener.programEditorRemoveZone (zone);
                return;
            }

        // The source card's loop handles (before the zone rows: the strips
        // sit below them, no overlap — but a hit on the strip must never
        // fall through to a row hit).
        if (geometry.sourceLoopStrip().contains (position))
        {
            beginLoopGesture (position);
            return;
        }
        if (geometry.sourceWave().contains (position))
        {
            // A wave tap selects the zone (no other semantics — the loop
            // handles live on the strip below).
            return;
        }

        // The key-zone strip: the edge drags + the middle-key audition.
        for (int zone = 0; zone < (int) program.zones.size(); ++zone)
            if (geometry.keyRow (zone).contains (position))
            {
                beginKeyGesture (zone, position);
                return;
            }

        // The shared card's value cells (the layer index is meaningless for
        // the program-level fields — the shell keys on the param id).
        if (geometry.sharedCard().contains (position))
        {
            for (int p = (int) sharedFilter; p <= (int) sharedRelease; ++p)
                if (geometry.sharedCell (p).contains (position))
                {
                    beginSharedGesture ((Param) p, position);
                    return;
                }
            return;
        }

        // The zone rows: the value cells (7 per row) — the layer-row twin.
        for (int zone = 0; zone < (int) program.zones.size(); ++zone)
        {
            if (zoneParamAt (zone, position) != paramCount)
            {
                beginZoneValueGesture (zone, position);
                return;
            }
            if (geometry.zoneRowArea (zone).contains (position))
            {
                selectedZone = zone;   // a row tap selects (the source card's feed follows)
                repaint();
                return;
            }
        }
    }

    // The fed zone copy's value for one zone/param (the display truth while
    // no drag is live; the drag's own value paints the cell).
    [[nodiscard]] int currentZoneValue (int zone, Param param) const
    {
        if (zone < 0 || zone >= (int) program.zones.size())
            return 0;
        return program.zones[(std::size_t) zone].values[(int) param];
    }

    // The fed zone's loop value (the loop pair rides the same values array —
    // ints, the persisted int64 domain fits the kMaxDecodedSamples bound).
    [[nodiscard]] int currentZoneLoop (int zone, Param param) const
    {
        return currentZoneValue (zone, param);
    }

    // The zone's middle key — the strip's tap audition's pitch (the key the
    // zone sounds as recorded at its root with).
    [[nodiscard]] int keyMiddle (int zone) const
    {
        return (currentZoneValue (zone, zoneKeyLow) + currentZoneValue (zone, zoneKeyHigh)) / 2;
    }

    // Which zone cell sits under the position (the name cell maps to
    // paramCount — nothing draggable).
    [[nodiscard]] Param zoneParamAt (int zone, const juce::Point<int>& position) const
    {
        for (int p = (int) zoneKeyLow; p <= (int) zoneLoopEnd; ++p)
            if (geometry.zoneValueCell (zone, p).contains (position))
                return (Param) p;
        return paramCount;
    }

    void beginZoneValueGesture (int zone, const juce::Point<int>& position)
    {
        dragging = true;
        dragKind = GestureKind::value;
        dragLayer = zone;   // the zone index rides the layer slot (the param id disambiguates)
        dragMoved = false;
        dragInverted = false;
        downPosition_ = position;
        dragParam = zoneParamAt (zone, position);
        if (dragParam == paramCount)
        {
            dragging = false;
            dragKind = GestureKind::none;
            return;
        }
        dragStartY = (float) position.y;
        dragStartValue = currentZoneValue (zone, dragParam);
        dragValue = dragStartValue;
    }

    void beginSharedGesture (Param param, const juce::Point<int>& position)
    {
        dragging = true;
        dragKind = GestureKind::value;
        dragLayer = -1;   // the program-level fields have no layer
        dragMoved = false;
        dragInverted = false;
        downPosition_ = position;
        dragParam = param;
        dragStartY = (float) position.y;
        dragStartValue = program.sharedValue ((int) param);
        dragValue = dragStartValue;
    }

    void beginKeyGesture (int zone, const juce::Point<int>& position)
    {
        // Edge grab (the band strip's mechanism): within edgeGrabPx of the
        // zone's keyLow/keyHigh edge the drag edits that edge; elsewhere the
        // gesture is a candidate audition.
        const int lowX = geometry.keyToX (currentZoneValue (zone, zoneKeyLow));
        const int highX = geometry.keyToX (currentZoneValue (zone, zoneKeyHigh));
        dragging = true;
        dragKind = GestureKind::keyRange;
        dragLayer = zone;
        dragMoved = false;
        dragInverted = false;
        downPosition_ = position;
        dragStartY = (float) position.y;
        selectedZone = zone;   // the strip's touch selects the zone (the source card follows)
        if (std::abs (position.x - lowX) <= Geometry::edgeGrabPx)
        {
            dragParam = zoneKeyLow;
            dragValue = currentZoneValue (zone, zoneKeyLow);
        }
        else if (std::abs (position.x - highX) <= Geometry::edgeGrabPx)
        {
            dragParam = zoneKeyHigh;
            dragValue = currentZoneValue (zone, zoneKeyHigh);
        }
        else
        {
            dragParam = paramCount;   // a plain tap: auditions at the middle key on release
            dragValue = currentZoneValue (zone, zoneKeyLow);
        }
        dragStartValue = dragValue;
    }

    void beginLoopGesture (const juce::Point<int>& position)
    {
        // The handle grab: within edgeGrabPx of the loopStart/loopEnd handle
        // the drag edits that handle (the SELECTED zone's loop — the card
        // feeds the selected zone; -1 selects nothing and the strip renders
        // honestly empty). A drag with NO domain fed would collapse every
        // position to loopStart 0 — refused by the early return (the strip
        // renders the honest "no peaks" state; no gesture against it).
        const int zone = selectedZone;
        if (zone < 0 || zone >= (int) program.zones.size() || waveDomainLength <= 0)
            return;
        dragging = true;
        dragKind = GestureKind::loopRange;
        dragLayer = zone;
        dragMoved = false;
        dragInverted = false;
        downPosition_ = position;
        dragStartY = (float) position.y;
        const int startX = geometry.loopToX (currentZoneLoop (zone, zoneLoopStart), waveDomainLength);
        const int endX = geometry.loopToX (currentZoneLoop (zone, zoneLoopEnd), waveDomainLength);
        if (std::abs (position.x - startX) <= Geometry::edgeGrabPx)
        {
            dragParam = zoneLoopStart;
            dragValue = currentZoneLoop (zone, zoneLoopStart);
        }
        else if (std::abs (position.x - endX) <= Geometry::edgeGrabPx)
        {
            dragParam = zoneLoopEnd;
            dragValue = currentZoneLoop (zone, zoneLoopEnd);
        }
        else
        {
            dragging = false;
            dragKind = GestureKind::none;   // a strip tap without a handle: nothing (honest drag-only surface)
            return;
        }
        dragStartValue = dragValue;
        dragValue = dragStartValue;
    }

    Listener& listener;

    // ---- the fed program copy (the display truth; the shell's mirror feeds it) ----
    PadSummary program;
    Geometry geometry;
    gc::core::engine::MuteGroupMask activityMask;    // engine state (the display truth)
    gc::core::engine::MuteGroupMask commandedActivity; // the overlay the chips last commanded
    int markerVelocity = -1;                          // UI-transient: -1 = no marker yet

    // ---- the live gesture ----
    bool dragging = false;
    GestureKind dragKind = GestureKind::none;
    int dragLayer = 0;
    Param dragParam = level;
    float dragStartY = 0.0f;
    int dragStartValue = 0;
    int dragValue = 0;
    bool dragMoved = false;
    bool dragInverted = false;
    juce::Point<int> downPosition_ {};

    // Story 12: the melodic card's UI-transient state — the selected zone
    // row (the source card's feed follows), the add-zone picker's armed flag
    // and the fed peaks (the waveform + the loop handles' domain).
    int selectedZone = -1;
    bool zoneAddArmed = false;
    std::vector<float> waveform;
    std::int64_t waveDomainLength = 0;

    void layoutPicker()
    {
        auto area = getLocalBounds();
        if (! pickerVisibleArea.isEmpty())
        {
            const auto clipped = area.getIntersection (pickerVisibleArea);
            if (! clipped.isEmpty())
                area = clipped;
        }
        picker.setBounds (area);
    }

    AssignPane picker;   // the shared library row model, reused as the add-layer chooser
    juce::Rectangle<int> pickerVisibleArea {};

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ProgramEditor)
};
} // namespace gc::ui

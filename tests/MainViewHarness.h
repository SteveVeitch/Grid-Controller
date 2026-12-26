// Story 48 (Epic 3 P4): inert MainView listener stubs and mouse-event helpers
// for headless tests that host a real gc::ui::MainView. The same shapes as the
// PadGridTests.cpp stubs, with the story-48 confirm-card outcome recorded.
// Test-only header; compiled into gc_ui_tests.
#pragma once

#include <doctest/doctest.h>

#include <cstdint>
#include <utility>
#include <vector>

#include "ui/MainView.h"
#include "ui/fw/Component.h"
#include "ui/fw/MouseEvent.h"
#include "base/String.h"
#include "base/StringArray.h"

namespace gc::test
{
struct MainListenerStub final : public gc::ui::MainView::Listener
{
    struct ConfirmChoice { gc::String key; bool confirmed; };

    std::vector<ConfirmChoice> confirmChoices;
    void mainViewConfirmChosen (const gc::String& key, bool confirmed) override
    {
        confirmChoices.push_back ({ key, confirmed });
    }

    void mainViewPlayPressed() override {}
    void mainViewStopPressed() override {}
    void mainViewLocateRequested (int) override {}
    void mainViewMetronomeSet (bool) override {}
    void mainViewRecordSet (bool) override {}
    void mainViewUndoPressed() override {}
    void mainViewRedoPressed() override {}
    void mainViewCountInSet (int) override {}
    void mainViewQuantiseStrengthSet (int) override {}
    void mainViewNoteRepeatSet (bool) override {}
    void mainViewQuantiseNow() override {}
    void mainViewTempoNudged (int) override {}
    void libraryRecordSet (bool) override {}
    void libraryRowOpened (const gc::String&) override {}
    void libraryTrimRequested (const gc::String&, std::int64_t, std::int64_t) override {}
    void libraryNormaliseRequested (const gc::String&) override {}
    void libraryAssignChosen (const gc::String&, int, int) override {}
    void libraryAuditionSet (const gc::String&, bool) override {}
    void libraryAssignToTrackChosen (const gc::String&, std::int64_t) override {}
    void libraryImportRequested() override {}
    void libraryTagsSet (const gc::String&, const gc::StringArray&) override {}
    void libraryRemoveRequested (const gc::String&) override {}
    void libraryRemoveConfirmed (const gc::String&) override {}
    void libraryResetConfirmed() override {}
    void libraryProjectsRequested() override {}
    void projectCreateRequested() override {}
    void projectOpenRequested (const gc::String&) override {}
    void projectRenameRequested (const gc::String&) override {}
    void projectDuplicateRequested() override {}
    void projectDeleteRequested (const gc::String&) override {}
    void projectResetRequested() override {}
};

struct GridListenerStub final : public gc::ui::PadGrid::Listener
{
    void padGridPlayHit (int, int, std::int64_t) override {}
    void padGridMuteSet (int, bool) override {}
    void padGridAssignChosen (int, int, const gc::String&) override {}
    void padGridTierChosen (int) override {}
    void padGridPadHeld (int, bool, std::int64_t) override {}
    void padGridNoteHit (int, int, std::int64_t) override {}
    void padGridNoteHeld (int, int, bool, std::int64_t) override {}
};

struct EditorListenerStub final : public gc::ui::ProgramEditor::Listener
{
    void programEditorParamPreview (int, int, int) override {}
    void programEditorParamCommit (int, int, int) override {}
    void programEditorPreviewCancelled() override {}
    void programEditorBandCommit (int, int, int) override {}
    void programEditorAudition (int, int) override {}
    void programEditorAddLayerChosen (const gc::String&) override {}
    void programEditorRemoveLayer (int) override {}
    void programEditorMuteGroupSet (int, bool) override {}
    void programEditorAddZoneChosen (const gc::String&) override {}
    void programEditorRemoveZone (int) override {}
    void programEditorKeyRangeCommit (int, int, int) override {}
    void programEditorKeyAudition (int, int) override {}
    void programEditorLoopCommit (int, int, int) override {}
    void programEditorOutputCommit (std::int64_t) override {}
};

struct StepsListenerStub final : public gc::ui::Sequencer::Listener
{
    void sequencerCellTapped (int, int, int) override {}
    void sequencerLaneCommitted (int, int, int, int) override {}
    void sequencerStepEdited (int, int, int, int, int, int = gc::core::kNoteUnset) override {}
    void sequencerStepDeleted (int, int, int, int = gc::core::kNoteUnset) override {}
    void sequencerLengthSet (int) override {}
    void sequencerSwingSet (int) override {}
    void sequencerCountInSet (int) override {}
    void sequencerQuantiseStrengthSet (int) override {}
    void sequencerNoteRepeatSet (bool) override {}
    void sequencerQuantiseNow() override {}
    void sequencerNoteLaneCommitted (int, int, int, int, int) override {}
    void sequencerNoteMoved (int, int, int, int, int) override {}
    void sequencerPresetChosen (int, int) override {}
    bool sequencerPresetAlreadyMatches (int, int) override { return false; }
};

struct MixerListenerStub final : public gc::ui::Mixer::Listener
{
    void mixerLevelPanPreview (std::int64_t, int, int) override {}
    void mixerLevelPanCommit (std::int64_t, int, int) override {}
    void mixerSendPreview (std::int64_t, int, int) override {}
    void mixerSendCommit (std::int64_t, int, int) override {}
    void mixerInsertTypeCommit (std::int64_t, int, int) override {}
    void mixerInsertParamPreview (std::int64_t, int, int, int) override {}
    void mixerInsertParamCommit (std::int64_t, int, int, int) override {}
    void mixerMasterLevelPreview (int) override {}
    void mixerMasterLevelCommit (int) override {}
    void mixerMuteSet (std::int64_t, bool) override {}
    void mixerSoloSet (std::int64_t, bool) override {}
    void mixerRoutingCommit (int, int, std::int64_t) override {}
    void mixerAddTrack() override {}
    void mixerRemoveTrack (std::int64_t) override {}
};

struct SessionListenerStub final : public gc::ui::SessionGrid::Listener
{
    void sessionSlotTapped (int, int) override {}
    void sessionSlotCaptureRequested (int) override {}
    void sessionCaptureArmSet (bool) override {}
    void sessionClipRenameCommit (std::int64_t, const gc::String&) override {}
    void sessionClipLengthCommit (std::int64_t, int) override {}
    void sessionClipFollowCommit (std::int64_t, int) override {}
    void sessionClipLoadToLive (std::int64_t) override {}
    void sessionClipRemove (std::int64_t) override {}
};

struct ArrangeListenerStub final : public gc::ui::ArrangeTimeline::Listener
{
    void arrangeSpanPlace (std::int64_t, int, int) override {}
    void arrangeSpanMove (const gc::core::project::ArrangementSpan&, int, int) override {}
    void arrangeSpanResize (const gc::core::project::ArrangementSpan&, int) override {}
    void arrangeSpanRemove (const gc::core::project::ArrangementSpan&) override {}
    void arrangePlaySet (bool) override {}
    void arrangeLocateRequested (int) override {}
    void arrangeRegionSelected (std::int64_t) override {}
    void arrangeRegionMove (const gc::core::project::AudioRegion&, int) override {}
    void arrangeRegionRemove (const gc::core::project::AudioRegion&) override {}
    void arrangeRegionEdit (const gc::core::project::AudioRegion&, const gc::core::project::AudioRegion&) override {}
    void arrangeExportRequested (bool, int, int) override {}
    void arrangeExportCancelled() override {}
};

// Owns the full set of inert listeners plus the MainView built on them.
struct MainViewFixture
{
    MainListenerStub mainListener;
    GridListenerStub gridListener;
    EditorListenerStub editorListener;
    StepsListenerStub stepsListener;
    MixerListenerStub mixerListener;
    SessionListenerStub sessionListener;
    ArrangeListenerStub arrangeListener;
    gc::ui::MainView view { gridListener, editorListener, stepsListener,
                            mainListener, mixerListener, sessionListener, arrangeListener };

    MainViewFixture (int width = 1180, int height = 900)
    {
        view.setVisible (true);
        view.setBounds (0, 0, width, height);
        view.resized();
    }
};

[[nodiscard]] inline gc::MouseEvent makeMouseEvent (gc::Component& component, gc::Point<float> position,
                                                    std::int64_t eventMs = 1000,
                                                    gc::ModifierKeys mods = gc::ModifierKeys { true, false })
{
    return gc::MouseEvent (position, position, component.getTopLeftInRoot(), eventMs, 0, mods);
}

// MainView owns ConfirmCard as its topmost child; reach the non-const child so
// headless tests can send it the same mouse/key events Root would deliver.
[[nodiscard]] inline gc::ui::ConfirmCard* findConfirmCard (gc::ui::MainView& view) noexcept
{
    for (int i = 0; i < view.getNumChildComponents(); ++i)
        if (auto* card = dynamic_cast<gc::ui::ConfirmCard*> (view.getChildComponent (i)))
            return card;
    return nullptr;
}
} // namespace gc::test

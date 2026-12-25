#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

namespace gc::ui
{
//==============================================================================
// Story 35 (Epic 2 W2, D35-b): the shared project browser overlay - a
// full-pane child of MainView (the ManualPane precedent: not an eighth tab,
// covers the pane, the transport strip and the tab bar, stops above the
// Bluetooth warning band). It lists the projects store, selects one and asks
// the shell (through Listener) for open/create/rename/duplicate/delete/reset.
// Nothing here touches the engine, the doc, the container or undo state; the
// selected row / rename draft / pending delete are UI-transient (AD-24).
//
// Geometry (44 px rows and cells, tokens only):
//   header      title readout PROJECTS, NEW (72 px), CLOSE (72 px)
//   action row  five equal cells (>= 44 px): OPEN RENAME DUPLICATE DEL RESET
//   list        vertical-only Viewport (44 px scrollbar, scrollOnDrag never)
//   rename row  in place of the action row: text field, DONE, CANCEL
//   delete card title DELETE PROJECT?, body, cells DELETE, CANCEL (danger)
//==============================================================================
class ProjectPane final : public juce::Component
{
public:
    class Listener
    {
    public:
        virtual ~Listener() = default;
        virtual void projectOpenRequested (const juce::String& name) = 0;
        virtual void projectCreateRequested() = 0;
        virtual void projectRenameRequested (const juce::String& newName) = 0;
        virtual void projectDuplicateRequested() = 0;
        virtual void projectDeleteRequested (const juce::String& name) = 0;
        virtual void projectResetRequested() = 0;
        // The overlay's CLOSE cell (defaulted so a listener implementing only
        // the six project operations still compiles; the pane hides itself).
        virtual void projectCloseRequested() {}
    };

    explicit ProjectPane (Listener& listenerIn);

    //==========================================================================
    // Feeds (message thread). The active project is highlighted; selection
    // defaults to the active project and stays on a still-present name.
    //==========================================================================
    void setProjects (const juce::StringArray& names, const juce::String& active);
    [[nodiscard]] juce::StringArray projects() const { return names_; }
    [[nodiscard]] const juce::String& activeProject() const { return active_; }
    [[nodiscard]] const juce::String& selectedProject() const { return selected_; }
    [[nodiscard]] bool isRenaming() const noexcept { return renaming_; }
    [[nodiscard]] const juce::String& pendingDelete() const { return pendingDelete_; }
    // Story 35 follow-up (cover hands-check): the delete confirmation card is
    // painted by the pane; the list Viewport child is hidden while it is up so
    // the card is visible and its cells receive the taps.
    [[nodiscard]] bool listViewportVisible() const noexcept { return listViewport.isVisible(); }
    [[nodiscard]] const juce::String& renameRefusal() const { return renameRefusal_; }

    // Queryable cell availability (D35-c; RENAME/DUPLICATE act on the open
    // project, so they are inert for any other selection).
    [[nodiscard]] bool actionEnabled (int index) const;

    //==========================================================================
    // Exact strings (the manual label scan and the tests read these).
    //==========================================================================
    [[nodiscard]] static const char* titleText() { return "PROJECTS"; }
    [[nodiscard]] static const char* projectsCardTitle() { return "PROJECTS:"; }
    [[nodiscard]] static const char* projectRefusedCardTitle() { return "PROJECT REFUSED:"; }
    [[nodiscard]] static const char* deleteTitleText() { return "DELETE PROJECT?"; }
    [[nodiscard]] static juce::String deleteBodyText (const juce::String& name)
    {
        return juce::String ("This removes ") + name
               + ".gcp and its autosave: its pads, patterns, tracks, clips, arrangement, "
                 "regions, mixer settings and undo history. The sample library is kept.";
    }
    [[nodiscard]] static const char* actionText (int index)
    {
        static const char* labels[5] = { "OPEN", "RENAME", "DUPLICATE", "DEL", "RESET" };
        return index >= 0 && index < 5 ? labels[index] : "";
    }

    //==========================================================================
    // Geometry (public for the headless tests; pane-local coordinates).
    //==========================================================================
    static constexpr int headerH = 52;
    static constexpr int rowH = 52;
    static constexpr int listRowH = 52;
    static constexpr int actionCount = 5;
    static constexpr int scrollBarW = 44;

    [[nodiscard]] juce::Rectangle<int> header() const;
    [[nodiscard]] juce::Rectangle<int> newCell() const;
    [[nodiscard]] juce::Rectangle<int> closeCell() const;
    [[nodiscard]] juce::Rectangle<int> actionRow() const;
    [[nodiscard]] juce::Rectangle<int> actionCell (int index) const;
    [[nodiscard]] juce::Rectangle<int> listArea() const;
    [[nodiscard]] juce::Rectangle<int> listViewportBounds() const;
    [[nodiscard]] juce::Rectangle<int> rowRect (int index) const;
    [[nodiscard]] juce::Rectangle<int> renameRow() const;
    [[nodiscard]] juce::Rectangle<int> renameFieldCell() const;
    [[nodiscard]] juce::Rectangle<int> renameDoneCell() const;
    [[nodiscard]] juce::Rectangle<int> renameCancelCell() const;
    [[nodiscard]] juce::Rectangle<int> deleteCardBounds() const;
    [[nodiscard]] juce::Rectangle<int> deleteConfirmCell() const;
    [[nodiscard]] juce::Rectangle<int> deleteCancelCell() const;
    [[nodiscard]] juce::TextEditor& renameEditor() noexcept { return renameField; }

    void paint (juce::Graphics& g) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent& event) override;
    void visibilityChanged() override;

private:
    struct ListContent final : public juce::Component
    {
        explicit ListContent (ProjectPane& ownerIn) : owner (ownerIn) {}
        void paint (juce::Graphics& g) override { owner.paintList (g); }
        void mouseDown (const juce::MouseEvent& event) override { owner.listMouseDown (event); }
        ProjectPane& owner;
    };

    void paintList (juce::Graphics& g);
    void listMouseDown (const juce::MouseEvent& event);
    [[nodiscard]] int rowAt (int y) const;
    void selectRow (int index);
    void commitRename();
    void cancelRename();
    void setPendingDelete (const juce::String& name);
    void layoutList();
    [[nodiscard]] bool rowSelected (int index) const;

    Listener& listener;
    juce::StringArray names_;
    juce::String active_;
    juce::String selected_;
    bool renaming_ = false;
    juce::String renameDraft_;
    juce::String renameRefusal_;
    juce::String pendingDelete_;
    juce::TextEditor renameField;
    ListContent listContent { *this };
    juce::Viewport listViewport;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ProjectPane)
};
} // namespace gc::ui

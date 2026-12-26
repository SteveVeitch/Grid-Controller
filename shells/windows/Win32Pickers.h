// Story 48 (Epic 3 P4, D48-b): the Windows pickers over the COM item dialogs
// (IFileOpenDialog / IFileSaveDialog). One implementation of the shared
// gc::ui::PlatformPickers interface. Each picker runs a modal dialog on the
// UI thread and calls its callback once (an empty result when cancelled).
//
// The pack import picker is a file dialog with a "Select folder" button
// (IFileDialogCustomize): the common item dialog cannot offer files and
// folders in one view, and the import accepts loose files, a kit-pack folder
// or .xpa archives. Clicking the button returns the folder the dialog is
// currently showing.
#pragma once

#ifndef NOMINMAX
    #define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
    #define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include "ui/PlatformPickers.h"

namespace gc::shell::windows
{
class Win32Pickers final : public gc::ui::PlatformPickers
{
public:
    explicit Win32Pickers (HWND ownerWindow) noexcept : owner (ownerWindow) {}

    void setOwnerWindow (HWND window) noexcept { owner = window; }

    void pickImportPaths (PathsDone done) override;
    void pickStemsFolder (PathDone done) override;
    void pickMixExportPath (PathDone done) override;
    void pickPatternExportPath (const gc::String& suggestedFileName, PathDone done) override;
    void pickPatternImportPath (PathDone done) override;

private:
    HWND owner = nullptr;
};
} // namespace gc::shell::windows

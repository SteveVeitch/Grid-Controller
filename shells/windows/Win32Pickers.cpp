#include "Win32Pickers.h"

#include <shlobj.h>
#include <shobjidl.h>
#include <wrl/client.h>

#include "base/Math.h"
#include "base/String.h"

#include <cwchar>
#include <string>

namespace gc::shell::windows
{
namespace
{
using Microsoft::WRL::ComPtr;

gc::String wideToUtf8 (const wchar_t* text)
{
    if (text == nullptr)
        return {};
    const int length = static_cast<int> (std::wcslen (text));
    if (length <= 0)
        return {};
    const int size = WideCharToMultiByte (CP_UTF8, 0, text, length, nullptr, 0, nullptr, nullptr);
    if (size <= 0)
        return {};
    std::string bytes (static_cast<std::size_t> (size), '\0');
    WideCharToMultiByte (CP_UTF8, 0, text, length, bytes.data(), size, nullptr, nullptr);
    return gc::String (bytes);
}

std::wstring toWide (const gc::String& text)
{
    const int length = text.getNumBytesAsUTF8();
    if (length <= 0)
        return {};
    const int size = MultiByteToWideChar (CP_UTF8, 0, text.toRawUTF8(), length, nullptr, 0);
    if (size <= 0)
        return {};
    std::wstring wide (static_cast<std::size_t> (size), L'\0');
    MultiByteToWideChar (CP_UTF8, 0, text.toRawUTF8(), length, wide.data(), size);
    return wide;
}

gc::String shellItemPath (IShellItem* item)
{
    if (item == nullptr)
        return {};
    PWSTR path = nullptr;
    const HRESULT result = item->GetDisplayName (SIGDN_FILESYSPATH, &path);
    if (FAILED (result) || path == nullptr)
        return {};
    gc::String text = wideToUtf8 (path);
    CoTaskMemFree (path);
    return text;
}

bool setInitialFolder (IFileDialog* dialog)
{
    PWSTR folder = nullptr;
    if (FAILED (SHGetKnownFolderPath (FOLDERID_Profile, 0, nullptr, &folder)) || folder == nullptr)
        return false;
    ComPtr<IShellItem> item;
    const HRESULT created = SHCreateItemFromParsingName (folder, nullptr, IID_PPV_ARGS (&item));
    CoTaskMemFree (folder);
    if (FAILED (created) || item == nullptr)
        return false;
    return SUCCEEDED (dialog->SetFolder (item.Get()));
}

void addFilter (IFileDialog* dialog, const wchar_t* name, const wchar_t* spec)
{
    const COMDLG_FILTERSPEC filters[] = { { name, spec } };
    gc::ignoreUnused (dialog->SetFileTypes (1, filters));
}

gc::StringArray runOpenDialog (HWND owner, const char* title, const char* filter,
                               bool multiSelect, bool addFolderButton)
{
    gc::StringArray picks;
    ComPtr<IFileOpenDialog> dialog;
    if (FAILED (CoCreateInstance (CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER,
                                  IID_PPV_ARGS (&dialog))) || dialog == nullptr)
        return picks;

    DWORD options = 0;
    gc::ignoreUnused (dialog->GetOptions (&options));
    options |= FOS_FORCEFILESYSTEM | FOS_FILEMUSTEXIST | FOS_PATHMUSTEXIST | FOS_NOCHANGEDIR;
    if (multiSelect)
        options |= FOS_ALLOWMULTISELECT;
    gc::ignoreUnused (dialog->SetOptions (options));

    const std::wstring wideTitle = toWide (title);
    gc::ignoreUnused (dialog->SetTitle (wideTitle.c_str()));
    const std::wstring wideFilter = toWide (filter);
    addFilter (dialog.Get(), wideFilter.c_str(), wideFilter.c_str());
    if (addFolderButton)
        addFilter (dialog.Get(), L"All files", L"*.*");
    setInitialFolder (dialog.Get());

    // The import picker's folder affordance (see the header): an event sink
    // for IFileDialogEvents (what Advise takes) that the dialog also QIs for
    // IFileDialogControlEvents to deliver OnButtonClicked.
    class FolderButtonEvents final : public IFileDialogEvents, public IFileDialogControlEvents
    {
    public:
        FolderButtonEvents (IFileDialog* dialogIn, DWORD buttonIdIn)
            : dialog (dialogIn), buttonId (buttonIdIn)
        {
            if (dialog != nullptr)
                dialog->AddRef();
        }
        ~FolderButtonEvents()
        {
            if (dialog != nullptr)
                dialog->Release();
        }

        bool folderPicked = false;
        gc::String folderPath;

        HRESULT STDMETHODCALLTYPE QueryInterface (REFIID riid, void** ppv) override
        {
            if (ppv == nullptr)
                return E_POINTER;
            if (riid == __uuidof (IUnknown) || riid == __uuidof (IFileDialogEvents)
                || riid == __uuidof (IFileDialogControlEvents))
            {
                *ppv = this;
                AddRef();
                return S_OK;
            }
            *ppv = nullptr;
            return E_NOINTERFACE;
        }
        ULONG STDMETHODCALLTYPE AddRef() override { return ++references; }
        ULONG STDMETHODCALLTYPE Release() override
        {
            const ULONG remaining = --references;
            if (remaining == 0)
                delete this;
            return remaining;
        }

        // IFileDialogEvents (the Advise entry; the picker only reacts to the
        // folder button through IFileDialogControlEvents).
        HRESULT STDMETHODCALLTYPE OnFileOk (IFileDialog*) override { return S_FALSE; }
        HRESULT STDMETHODCALLTYPE OnFolderChanging (IFileDialog*, IShellItem*) override { return S_OK; }
        HRESULT STDMETHODCALLTYPE OnFolderChange (IFileDialog*) override { return S_OK; }
        HRESULT STDMETHODCALLTYPE OnSelectionChange (IFileDialog*) override { return S_OK; }
        HRESULT STDMETHODCALLTYPE OnShareViolation (IFileDialog*, IShellItem*, FDE_SHAREVIOLATION_RESPONSE*) override { return S_OK; }
        HRESULT STDMETHODCALLTYPE OnTypeChange (IFileDialog*) override { return S_OK; }
        HRESULT STDMETHODCALLTYPE OnOverwrite (IFileDialog*, IShellItem*, FDE_OVERWRITE_RESPONSE*) override { return S_OK; }

        // IFileDialogControlEvents
        HRESULT STDMETHODCALLTYPE OnItemSelected (IFileDialogCustomize*, DWORD, DWORD) override { return S_OK; }

        HRESULT STDMETHODCALLTYPE OnButtonClicked (IFileDialogCustomize*, DWORD controlId) override
        {
            if (controlId != buttonId || dialog == nullptr)
                return S_OK;
            ComPtr<IShellItem> folder;
            if (SUCCEEDED (dialog->GetFolder (&folder)) && folder != nullptr)
            {
                folderPath = shellItemPath (folder.Get());
                folderPicked = folderPath.isNotEmpty();
                if (folderPicked)
                {
                    ComPtr<IOleWindow> oleWindow;
                    if (SUCCEEDED (dialog->QueryInterface (IID_PPV_ARGS (&oleWindow))) && oleWindow != nullptr)
                    {
                        HWND hwnd = nullptr;
                        if (SUCCEEDED (oleWindow->GetWindow (&hwnd)) && hwnd != nullptr)
                            PostMessageW (hwnd, WM_CLOSE, 0, 0);
                    }
                }
            }
            return S_OK;
        }

        HRESULT STDMETHODCALLTYPE OnCheckButtonToggled (IFileDialogCustomize*, DWORD, BOOL) override { return S_OK; }
        HRESULT STDMETHODCALLTYPE OnControlActivating (IFileDialogCustomize*, DWORD) override { return S_OK; }

    private:
        ULONG references = 1;
        IFileDialog* dialog = nullptr;
        DWORD buttonId = 0;
    };

    constexpr DWORD kSelectFolderButtonId = 1001;
    FolderButtonEvents* events = nullptr;
    DWORD cookie = 0;
    if (addFolderButton)
    {
        ComPtr<IFileDialogCustomize> customize;
        if (SUCCEEDED (dialog->QueryInterface (IID_PPV_ARGS (&customize))) && customize != nullptr)
        {
            gc::ignoreUnused (customize->AddPushButton (kSelectFolderButtonId, L"Select folder"));
            events = new FolderButtonEvents (dialog.Get(), kSelectFolderButtonId);
            gc::ignoreUnused (dialog->Advise (static_cast<IFileDialogEvents*> (events), &cookie));
        }
    }

    const HRESULT shown = dialog->Show (owner);

    if (events != nullptr)
    {
        if (cookie != 0)
            gc::ignoreUnused (dialog->Unadvise (cookie));
        const bool pickedFolder = events->folderPicked;
        const gc::String folderPath = events->folderPath;
        events->Release();
        if (pickedFolder)
        {
            picks.add (folderPath);
            return picks;
        }
    }

    if (FAILED (shown))
        return picks;   // cancelled (HRESULT_FROM_WIN32(ERROR_CANCELLED))

    if (multiSelect)
    {
        ComPtr<IShellItemArray> results;
        if (SUCCEEDED (dialog->GetResults (&results)) && results != nullptr)
        {
            DWORD count = 0;
            gc::ignoreUnused (results->GetCount (&count));
            for (DWORD index = 0; index < count; ++index)
            {
                ComPtr<IShellItem> item;
                if (SUCCEEDED (results->GetItemAt (index, &item)) && item != nullptr)
                {
                    const gc::String path = shellItemPath (item.Get());
                    if (path.isNotEmpty())
                        picks.add (path);
                }
            }
        }
    }
    else
    {
        ComPtr<IShellItem> item;
        if (SUCCEEDED (dialog->GetResult (&item)) && item != nullptr)
        {
            const gc::String path = shellItemPath (item.Get());
            if (path.isNotEmpty())
                picks.add (path);
        }
    }
    return picks;
}

gc::String runFolderDialog (HWND owner, const char* title)
{
    ComPtr<IFileOpenDialog> dialog;
    if (FAILED (CoCreateInstance (CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER,
                                  IID_PPV_ARGS (&dialog))) || dialog == nullptr)
        return {};
    DWORD options = 0;
    gc::ignoreUnused (dialog->GetOptions (&options));
    options |= FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST | FOS_NOCHANGEDIR;
    gc::ignoreUnused (dialog->SetOptions (options));
    const std::wstring wideTitle = toWide (title);
    gc::ignoreUnused (dialog->SetTitle (wideTitle.c_str()));
    setInitialFolder (dialog.Get());
    if (FAILED (dialog->Show (owner)))
        return {};
    ComPtr<IShellItem> item;
    if (FAILED (dialog->GetResult (&item)) || item == nullptr)
        return {};
    return shellItemPath (item.Get());
}

gc::String runSaveDialog (HWND owner, const char* title, const char* filter,
                          const char* suggestedName, const wchar_t* defaultExtension)
{
    ComPtr<IFileSaveDialog> dialog;
    if (FAILED (CoCreateInstance (CLSID_FileSaveDialog, nullptr, CLSCTX_INPROC_SERVER,
                                  IID_PPV_ARGS (&dialog))) || dialog == nullptr)
        return {};
    DWORD options = 0;
    gc::ignoreUnused (dialog->GetOptions (&options));
    options |= FOS_OVERWRITEPROMPT | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST | FOS_NOCHANGEDIR
               | FOS_NOREADONLYRETURN;
    gc::ignoreUnused (dialog->SetOptions (options));
    const std::wstring wideTitle = toWide (title);
    gc::ignoreUnused (dialog->SetTitle (wideTitle.c_str()));
    const std::wstring wideFilter = toWide (filter);
    addFilter (dialog.Get(), wideFilter.c_str(), wideFilter.c_str());
    const std::wstring wideName = toWide (suggestedName);
    gc::ignoreUnused (dialog->SetFileName (wideName.c_str()));
    gc::ignoreUnused (dialog->SetDefaultExtension (defaultExtension));
    setInitialFolder (dialog.Get());
    if (FAILED (dialog->Show (owner)))
        return {};
    ComPtr<IShellItem> item;
    if (FAILED (dialog->GetResult (&item)) || item == nullptr)
        return {};
    return shellItemPath (item.Get());
}
} // namespace

void Win32Pickers::pickImportPaths (PathsDone done)
{
    const gc::StringArray picks = runOpenDialog (owner, gc::ui::PlatformPickers::importTitle(),
                                                 gc::ui::PlatformPickers::importFilter(),
                                                 true, true);
    if (done)
        done (picks);
}

void Win32Pickers::pickStemsFolder (PathDone done)
{
    const gc::String path = runFolderDialog (owner, gc::ui::PlatformPickers::stemsFolderTitle());
    if (done)
        done (path);
}

void Win32Pickers::pickMixExportPath (PathDone done)
{
    const gc::String path = runSaveDialog (owner, gc::ui::PlatformPickers::mixExportTitle(),
                                           gc::ui::PlatformPickers::mixExportFilter(),
                                           gc::ui::PlatformPickers::mixExportFileName(), L"wav");
    if (done)
        done (path);
}

void Win32Pickers::pickPatternExportPath (const gc::String& suggestedFileName, PathDone done)
{
    const gc::String path = runSaveDialog (owner, gc::ui::PlatformPickers::patternExportTitle(),
                                           gc::ui::PlatformPickers::patternExportFilter(),
                                           suggestedFileName.toRawUTF8(), L"gcpat");
    if (done)
        done (path);
}

void Win32Pickers::pickPatternImportPath (PathDone done)
{
    const gc::StringArray picks = runOpenDialog (owner, gc::ui::PlatformPickers::patternImportTitle(),
                                                 gc::ui::PlatformPickers::patternImportFilter(),
                                                 false, false);
    if (done)
        done (picks.isEmpty() ? gc::String() : picks[0]);
}
} // namespace gc::shell::windows

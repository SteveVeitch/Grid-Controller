# Windows test-bed exe (story 1). The only place WASAPI and platform audio code
# may live (AD-1). Consumes the same gc_core and the shared gc_ui component tree
# - no forked core or UI logic.
#
# Story 48 (Epic 3 P4): the shell hosts the shared tree on its own Win32 host
# (Win32Host) with the COM item dialogs (Win32Pickers) and the shared
# ConfirmCard; it links no toolkit module.

add_executable (grid-controller-windows
    main.cpp
    WasapiAudioPort.h
    WasapiAudioPort.cpp
    WasapiCapturePort.h
    WasapiCapturePort.cpp
    WasapiOutputRouteSource.h
    WasapiOutputRouteSource.cpp
    PlainFsAdapter.h
    PlainFsAdapter.cpp
    Win32Host.h
    Win32Host.cpp
    Win32Keyboard.h
    Win32Keyboard.cpp
    Win32Pickers.h
    Win32Pickers.cpp
    ShellDirs.h
    ../common/ShellFiles.h)

target_link_libraries (grid-controller-windows
    PRIVATE
        gc_core
        gc_ui    # the shared ui/fw component tree (stories 47/48)
        ole32    # COM: CoInitializeEx, CoCreateInstance, PropVariantClear
        comdlg32 # the COM item dialogs (story 48 pickers)
        shell32  # SHGetKnownFolderPath, SHCreateItemFromParsingName
        uuid     # CLSID_FileOpenDialog / CLSID_FileSaveDialog
        gdi32    # system font loading (GetFontData)
        user32
        advapi32 # registry font lookup
        winmm)   # timeBeginPeriod for stable RT-pump wait granularity

target_compile_definitions (grid-controller-windows
    PRIVATE
        NOMINMAX
        WIN32_LEAN_AND_MEAN
        _WIN32_WINNT=0x0A00
        WINVER=0x0A00)

# Story 48: the story-41 Windows host-spike exe is retired (the production host
# is Win32Host above; the spike card's measurements live in the story records).
# The GC_HOST_SPIKE option and gc_fw_spike stay for the story-49 Android host.
option (GC_HOST_SPIKE "Build the story-41 host spike card (off by default)" OFF)

# Windows test-bed exe (story 1). The only place WASAPI and platform audio code
# may live (AD-1). Consumes the same gc_core and (from story 6) the shared
# gc_ui component tree — no forked core or UI logic.

add_executable (grid-controller-windows
    main.cpp
    WasapiAudioPort.h
    WasapiAudioPort.cpp
    WasapiCapturePort.h
    WasapiCapturePort.cpp
    WasapiOutputRouteSource.h
    WasapiOutputRouteSource.cpp
    PlainFsAdapter.h
    PlainFsAdapter.cpp)

target_link_libraries (grid-controller-windows
    PRIVATE
        gc_core
        gc_ui    # the shared pad grid + assignment pane (story 6, --ui mode)
        ole32    # COM: CoInitializeEx, CoCreateInstance, PropVariantClear
        winmm)   # timeBeginPeriod for stable RT-pump wait granularity

# Plain FsAdapter is juce_core-only (no WASAPI), so the core tests may compile
# the same adapter TU — see tests/CMakeLists.txt.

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
        juce::juce_audio_basics   # the WASAPI port headers (story 44: no longer transitive from gc_core)
        ole32    # COM: CoInitializeEx, CoCreateInstance, PropVariantClear
        winmm)   # timeBeginPeriod for stable RT-pump wait granularity

# Story 41 (Epic 3 P1): the host spike test card behind GC_HOST_SPIKE (OFF by
# default). The production exe above and every test target stay unchanged.
option (GC_HOST_SPIKE "Build the story-41 host spike card (off by default)" OFF)
if (GC_HOST_SPIKE)
    add_executable (grid-controller-host-spike
        HostSpikeMain.cpp
        Win32Host.h
        Win32Host.cpp)

    target_link_libraries (grid-controller-host-spike
        PRIVATE
            gc_fw_spike
            user32
            gdi32
            advapi32)

    target_compile_definitions (grid-controller-host-spike
        PRIVATE
            NOMINMAX
            WIN32_LEAN_AND_MEAN
            _WIN32_WINNT=0x0A00
            WINVER=0x0A00)
endif()

# Plain FsAdapter is juce_core-only (no WASAPI), so the core tests may compile
# the same adapter TU — see tests/CMakeLists.txt.

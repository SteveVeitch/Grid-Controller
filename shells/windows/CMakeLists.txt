# Windows test-bed exe (story 1). The only place WASAPI and platform audio code
# may live (AD-1). Consumes the same gc_core sources — no forked core logic.

add_executable (grid-controller-windows
    main.cpp
    WasapiAudioPort.h
    WasapiAudioPort.cpp
    PlainFsAdapter.h
    PlainFsAdapter.cpp)

target_link_libraries (grid-controller-windows
    PRIVATE
        gc_core
        ole32    # COM: CoInitializeEx, CoCreateInstance, PropVariantClear
        winmm)   # timeBeginPeriod for stable RT-pump wait granularity

# Plain FsAdapter is juce_core-only (no WASAPI), so the core tests may compile
# the same adapter TU — see tests/CMakeLists.txt.

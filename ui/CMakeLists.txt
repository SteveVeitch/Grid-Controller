# gc_ui — the shared JUCE component tree (AD-1). A client of the core: it
# issues nothing itself, it renders state and hands gestures to the shell
# through its listener interfaces. Consumed by BOTH shells — no per-shell UI
# forks. No platform code, no audio I/O, no storage: shell entry stays in
# shells/ (AD-1).

add_library (gc_ui STATIC
    PadGrid.h
    PadGrid.cpp
    ProgramEditor.h
    ProgramEditor.cpp
    Sequencer.h
    Sequencer.cpp
    SampleEditor.h
    SampleEditor.cpp
    LibraryPane.h
    LibraryPane.cpp
    Mixer.h
    Mixer.cpp
    SessionGrid.h
    SessionGrid.cpp
    ArrangeTimeline.h
    ArrangeTimeline.cpp
    MainView.h
    MainView.cpp
    AssignPane.h)   # header-only (component + ListBoxModel inline)

# The ui headers include core headers as "Constants.h" / "engine/Telemetry.h",
# and the shells include this tree as "ui/PadGrid.h" — the repo root is the
# include root (gc_core publishes the same root).
target_include_directories (gc_ui PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/..")

target_link_libraries (gc_ui
    PUBLIC
        gc_core
        juce::juce_gui_basics)   # the only GUI module the shared tree needs

# Core tests (doctest): tone bit-determinism, FS-port round trip, visible failure
# reasons (story 1), plus the story-3 substrate: port atomicity extensions, the
# AD-11 lock protocol, the versioned container, the bounded inverse-diff undo
# stack, the quiescence gate, and the process-death restore — proving the core is
# testable without platform dependencies.
#
# The FS round trip and the story-3 save tests exercise the real PlainFsAdapter.
# That TU is juce_core-only (no WASAPI, no juce_audio_devices), so the test may
# compile the same adapter source the shell uses — the port contract is tested
# against a true implementation.

add_executable (gc_core_tests
    CoreTests.cpp
    ProjectTests.cpp
    LibraryTests.cpp
    EngineTests.cpp
    "${PROJECT_SOURCE_DIR}/shells/windows/PlainFsAdapter.cpp"
    "${PROJECT_SOURCE_DIR}/shells/windows/PlainFsAdapter.h")

target_include_directories (gc_core_tests PRIVATE "${PROJECT_SOURCE_DIR}/shells/windows")

target_link_libraries (gc_core_tests
    PRIVATE
        gc_core
        doctest::doctest)

add_test (NAME gc_core_tests COMMAND gc_core_tests)

# The shared PadGrid's touch semantics (story 6): headless, no message loop —
# the component IS the surface of the I/O-matrix rows the core tests cannot
# reach (unassigned silence, the bank remap, the mute mode's target-state
# derivation from the commanded overlay). Links gc_ui for the component +
# juce_gui_basics.
add_executable (gc_ui_tests
    PadGridTests.cpp)

target_link_libraries (gc_ui_tests
    PRIVATE
        gc_ui
        doctest::doctest)

add_test (NAME gc_ui_tests COMMAND gc_ui_tests)

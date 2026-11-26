# Core tests (doctest): tone bit-determinism, FS-port round trip, visible failure
# reasons — proving the core is testable without platform dependencies.
#
# The FS round trip exercises the real PlainFsAdapter. That TU is juce_core-only
# (no WASAPI, no juce_audio_devices), so the test may compile the same adapter
# source the shell uses — the port contract is tested against a true implementation.

add_executable (gc_core_tests
    CoreTests.cpp
    "${PROJECT_SOURCE_DIR}/shells/windows/PlainFsAdapter.cpp"
    "${PROJECT_SOURCE_DIR}/shells/windows/PlainFsAdapter.h")

target_include_directories (gc_core_tests PRIVATE "${PROJECT_SOURCE_DIR}/shells/windows")

target_link_libraries (gc_core_tests
    PRIVATE
        gc_core
        doctest::doctest)

add_test (NAME gc_core_tests COMMAND gc_core_tests)

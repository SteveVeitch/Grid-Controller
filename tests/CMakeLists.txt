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
    BaseTests.cpp
    ProjectTests.cpp
    LibraryTests.cpp
    PackImporterTests.cpp
    EngineTests.cpp
    EngineSanitizerTests.cpp
    ExportTests.cpp
    StepLengthTests.cpp
    StepPresetTests.cpp
    PatternFileTests.cpp
    AcceptanceScenarioTests.cpp
    "${PROJECT_SOURCE_DIR}/shells/android/AcceptanceScenario.cpp"
    "${PROJECT_SOURCE_DIR}/shells/android/AcceptanceScenario.h"
    "${PROJECT_SOURCE_DIR}/shells/windows/PlainFsAdapter.cpp"
    "${PROJECT_SOURCE_DIR}/shells/windows/PlainFsAdapter.h")

target_include_directories (gc_core_tests PRIVATE
    "${PROJECT_SOURCE_DIR}"
    "${PROJECT_SOURCE_DIR}/shells/windows"
    "${PROJECT_SOURCE_DIR}/shells/android")

target_compile_definitions (gc_core_tests PRIVATE
    GC_EPIC3_FIXTURES_DIR="${PROJECT_SOURCE_DIR}/tests/fixtures/epic3")

target_link_libraries (gc_core_tests
    PRIVATE
        gc_core
        gc_toolkit_bridge
        juce::juce_core
        doctest::doctest)

add_test (NAME gc_core_tests COMMAND gc_core_tests)

# The shared components' touch semantics (stories 6/9/11): headless, no message
# loop — the components ARE the surface of the I/O-matrix rows the core tests
# cannot reach (PadGrid: unassigned silence, the bank remap, the mute mode's
# target-state derivation from the commanded overlay. Sequencer: the tap/lane/
# editor/settings gestures, the one-home feeds and the shared geometry.
# LibraryPane + SampleEditor: the rows/search/origin-chip feeds, the capture
# card's record tap and disabled refusal, the editor's commit-once-on-TRIM and
# unchanged-commits-nothing, the assign gesture, the audition toggle, and the
# 44 dp floor). The doctest main lives in PadGridTests.cpp; the other files are
# case files. Links gc_ui for the components + gc_toolkit_bridge/juce_core for
# the still-toolkit-typed fixtures (ShellOrchestrationTests, PlainFsAdapter).
add_executable (gc_ui_tests
    PadGridTests.cpp
    SequencerTests.cpp
    LibraryPaneTests.cpp
    MixerTests.cpp
    SessionTests.cpp
    ManualTests.cpp
    ShellOrchestrationTests.cpp
    FwCanvasTests.cpp
    FwComponentTests.cpp
    FwTestFonts.cpp
    FwTestFonts.h
    MainViewHarness.h
    Win32ShellTests.cpp
    "${PROJECT_SOURCE_DIR}/shells/windows/PlainFsAdapter.cpp"
    "${PROJECT_SOURCE_DIR}/shells/windows/PlainFsAdapter.h")

target_include_directories (gc_ui_tests PRIVATE
    "${PROJECT_SOURCE_DIR}/shells/windows")

target_link_libraries (gc_ui_tests
    PRIVATE
        gc_ui
        gc_toolkit_bridge
        juce::juce_core
        doctest::doctest)

if (WIN32)
    target_sources (gc_ui_tests PRIVATE
        "${PROJECT_SOURCE_DIR}/shells/windows/Win32Host.cpp"
        "${PROJECT_SOURCE_DIR}/shells/windows/Win32Host.h"
        "${PROJECT_SOURCE_DIR}/shells/windows/Win32Keyboard.cpp"
        "${PROJECT_SOURCE_DIR}/shells/windows/Win32Keyboard.h")
    target_compile_definitions (gc_ui_tests PRIVATE _WIN32_WINNT=0x0A00 WINVER=0x0A00)
    target_link_libraries (gc_ui_tests PRIVATE gdi32 user32 advapi32)
endif()

add_test (NAME gc_ui_tests COMMAND gc_ui_tests)

# Story 23: the compiled manual is GENERATED from the master Markdown at build
# time. This check fails if the committed master (or the generator) drifts from
# the generated TU in the build tree — the same source the UI tests link.
# Story 40 (Epic 3): the pre-cutover behaviour fixtures. An opt-in capture tool,
# NOT a ctest: it regenerates tests/fixtures/epic3/ while the toolkit is still
# linked. The committed fixtures are the record; the gate stays 4/4.
add_executable (gc_capture_epic3 tools/CaptureTool.cpp)
target_link_libraries (gc_capture_epic3
    PRIVATE
        gc_core
        gc_toolkit_bridge
        juce::juce_core
        juce::juce_audio_basics
        juce::juce_audio_formats
        juce::juce_cryptography)

add_test (NAME manual_source_check
    COMMAND ${Python3_EXECUTABLE} "${PROJECT_SOURCE_DIR}/scripts/generate_manual.py"
            --source "${PROJECT_SOURCE_DIR}/docs/manual/GridController-User-Manual.md"
            --ui-dir "${PROJECT_SOURCE_DIR}/ui" --version "${PROJECT_VERSION}"
            --check "${CMAKE_BINARY_DIR}/ui/manual/ManualContent.cpp")

# Story 25 (Epic 1 retro A13): the shell-twin parity check. Fails on a drifted
# same-signature method pair between the two shells (an A4-class defect) that
# is not in the script's reasoned allow-list, on the duplicated-line ratchet
# rising, and on a method extracted to ui/ being re-forked into a shell.
add_test (NAME shell_twin_parity_check
    COMMAND ${Python3_EXECUTABLE} "${PROJECT_SOURCE_DIR}/scripts/shell_twin_parity.py"
            --windows "${PROJECT_SOURCE_DIR}/shells/windows/main.cpp"
            --android "${PROJECT_SOURCE_DIR}/shells/android/AndroidShell.cpp")

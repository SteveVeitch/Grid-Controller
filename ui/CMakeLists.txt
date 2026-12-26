# gc_ui - the shared ui/fw component tree (AD-1). A client of the core: it
# issues nothing itself, it renders state and hands gestures to the shell
# through its listener interfaces. Consumed by BOTH shells - no per-shell UI
# forks. No platform code, no audio I/O, no storage: shell entry stays in
# shells/ (AD-1).

option (GC_HOST_SPIKE "Build the story-41 host spike card (off by default)" OFF)

get_filename_component (gc_repo_root "${CMAKE_CURRENT_SOURCE_DIR}/.." ABSOLUTE)

# Story 45 (Epic 3 P3): the vendored stb_truetype implementation compiled once
# and shared by gc_ui and the story-41 spike card (one set of symbols).
add_library (gc_stb_truetype STATIC fw/StbTruetype.cpp)
target_include_directories (gc_stb_truetype PUBLIC "${gc_repo_root}")
if (MSVC)
    target_compile_options (gc_stb_truetype PRIVATE "/external:I${gc_repo_root}/third_party/stb")
else()
    target_compile_options (gc_stb_truetype PRIVATE "-isystem${gc_repo_root}/third_party/stb")
endif()

add_library (gc_ui STATIC
    fw/All.h
    fw/FwMacros.h
    fw/Colour.h
    fw/Geometry.h
    fw/Justification.h
    fw/Canvas.h
    fw/Canvas.cpp
    fw/Image.h
    fw/TextCache.h
    fw/TextCache.cpp
    fw/Font.h
    fw/Font.cpp
    fw/Graphics.h
    fw/Graphics.cpp
    fw/MouseEvent.h
    fw/Component.h
    fw/Component.cpp
    fw/Timer.h
    fw/Timer.cpp
    fw/TextEditor.h
    fw/TextEditor.cpp
    fw/Viewport.h
    fw/Viewport.cpp
    fw/Root.h
    fw/Root.cpp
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
    ManualContent.h
    ManualMarkup.cpp
    ManualPane.h
    ManualPane.cpp
    ProjectPane.h
    ProjectPane.cpp
    ShellOrchestration.h
    ShellOrchestration.cpp
    AssignPane.h
    ConfirmCard.h
    ConfirmCard.cpp
    PlatformPickers.h)   # header-only interfaces (story 48)

# Story 23: the user manual is authored once in docs/manual/ and generated at
# build time into compiled content (embedded in gc_ui for both shells - no
# asset plumbing) and a standalone HTML page for the release. Nothing generated
# is committed; tests' manual_source_check catches any drift.
set (gc_manual_master "${CMAKE_CURRENT_SOURCE_DIR}/../docs/manual/GridController-User-Manual.md")
set (gc_manual_dir   "${CMAKE_CURRENT_BINARY_DIR}/manual")
set (gc_manual_cpp   "${gc_manual_dir}/ManualContent.cpp")
set (gc_manual_html  "${gc_manual_dir}/GridController-User-Manual.html")
add_custom_command (
    OUTPUT "${gc_manual_cpp}" "${gc_manual_html}"
    COMMAND ${Python3_EXECUTABLE} "${CMAKE_CURRENT_SOURCE_DIR}/../scripts/generate_manual.py"
            --source "${gc_manual_master}"
            --ui-dir "${CMAKE_CURRENT_SOURCE_DIR}"
            --version "${PROJECT_VERSION}"
            --cpp "${gc_manual_cpp}" --html "${gc_manual_html}"
    DEPENDS "${gc_manual_master}" "${CMAKE_CURRENT_SOURCE_DIR}/../scripts/generate_manual.py"
    COMMENT "Generating the user manual (C++ content + HTML)"
    VERBATIM)
target_sources (gc_ui PRIVATE "${gc_manual_cpp}")

# The ui headers include core headers as "Constants.h" / "engine/Telemetry.h",
# and the shells include this tree as "ui/PadGrid.h" - the repo root is the
# include root (gc_core publishes the same root).
target_include_directories (gc_ui PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/..")

# Story 44 (Epic 3): gc_core links no toolkit module; the transitional
# ToolkitTextBridge.h now lives at the repository root and the shells/ and
# test trees keep including it by name until stories 48-49 delete the last
# toolkit-typed consumer. Story 47: gc_ui itself no longer needs it.
add_library (gc_toolkit_bridge INTERFACE)
target_include_directories (gc_toolkit_bridge INTERFACE "${CMAKE_CURRENT_SOURCE_DIR}/..")

if (MSVC)
    target_compile_options (gc_ui PRIVATE "/external:I${gc_repo_root}/third_party/stb")
else()
    target_compile_options (gc_ui PRIVATE "-isystem${gc_repo_root}/third_party/stb")
endif()

# Story 47 (Epic 3 P3): the panes are drawn and driven by ui/fw only; gc_ui
# links no toolkit module (the shells keep the old window until stories 48-49).
target_link_libraries (gc_ui
    PUBLIC
        gc_core
        gc_stb_truetype)

# Story 41 (Epic 3 P1): the throwaway host-spike card. Story 46 pinned its
# Root as SpikeRoot (ui/fw/SpikeRoot.{h,cpp}) so the measurements stay
# runnable beside the new component Root in gc_ui. OFF by default: the
# default gate (ctest, the production exe and UI tests) does not compile or
# link any of this.
if (GC_HOST_SPIKE)
    add_library (gc_fw_spike STATIC
        fw/PixelBuffer.h
        fw/SpikeRoot.h
        fw/SpikeRoot.cpp
        fw/SpikeCanvas.h
        fw/SpikeCanvas.cpp
        fw/SpikeCard.h
        fw/SpikeCard.cpp)
    target_include_directories (gc_fw_spike PUBLIC "${gc_repo_root}")
    target_link_libraries (gc_fw_spike PUBLIC gc_stb_truetype)
    if (MSVC)
        target_compile_options (gc_fw_spike PRIVATE "/external:I${gc_repo_root}/third_party/stb")
    else()
        target_compile_options (gc_fw_spike PRIVATE "-isystem${gc_repo_root}/third_party/stb")
    endif()
endif()

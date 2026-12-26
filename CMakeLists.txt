# Grid Controller — root build (story 1: core/shell skeleton and first sound).
#
# AD-14: one CMake core consumed by thin shells. The Windows shell in
# shells/windows/ consumes the same gc_core sources; the Android shell (story 2)
# will consume the same core through Gradle + CMake — no forked core build logic.

cmake_minimum_required (VERSION 3.28)

project (GridController VERSION 1.0.1 LANGUAGES C CXX)

set (CMAKE_CXX_STANDARD 20)
set (CMAKE_CXX_STANDARD_REQUIRED ON)
set (CMAKE_CXX_EXTENSIONS OFF)

if (NOT CMAKE_BUILD_TYPE)
    set (CMAKE_BUILD_TYPE Release)
endif()

# AD-7: strict IEEE — no fast-math. FMA contraction stays under compiler control
# within expressions (/fp:precise on MSVC, -ffp-contract=off elsewhere); nothing in
# the build enables reassociation or relaxed floating point on either target.
#
# Warnings: our own code is /W4 /WX. JUCE and doctest are third-party and are
# marked external so their headers can never trip /WX.
if (MSVC)
    add_compile_options (/W4 /WX /permissive- /fp:precise /external:W0)
else()
    add_compile_options (-Wall -Wextra -Werror -ffp-contract=off)
endif()

include (FetchContent)

set (JUCE_BUILD_EXTRAS   OFF CACHE BOOL "" FORCE)
set (JUCE_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)

FetchContent_Declare (JUCE
    GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
    GIT_TAG        9.0.6        # pinned — architecture spine stack table
    GIT_SHALLOW    TRUE)

FetchContent_Declare (doctest
    GIT_REPOSITORY https://github.com/doctest/doctest.git
    GIT_TAG        v2.4.12
    GIT_SHALLOW    TRUE)

FetchContent_MakeAvailable (JUCE doctest)

if (MSVC)
    # Attached form (/external:I<path>) — keeps a path containing spaces as one
    # command-line token for cl.
    add_compile_options ("/external:I${juce_SOURCE_DIR}")
    add_compile_options ("/external:I${doctest_SOURCE_DIR}")
else()
    # Story 2, AD-7/AD-14: the NDK (clang) build keeps the first-party -Werror, so
    # the fetched third-party trees get the same treatment the MSVC external block
    # gives them — attached form (-isystem<path>) keeps a path containing spaces as
    # one command-line token for the driver. Settles the story-1 deferred-work
    # ledger item at the first Android configure.
    add_compile_options ("-isystem${juce_SOURCE_DIR}/modules")
    add_compile_options ("-isystem${doctest_SOURCE_DIR}/doctest")

    # -isystem entries are searched after plain -I dirs, and the JUCE module
    # targets add ${juce_SOURCE_DIR}/modules (doctest adds its own dir) as plain
    # INTERFACE include dirs — the target property is what actually demotes those
    # include dirs to system headers (CMake ≥ 3.25). Kept MSVC-only-out to leave
    # the Windows build byte-identical to story 1.
    get_property (juce_module_targets GLOBAL PROPERTY _juce_module_names)
    foreach (module_target IN LISTS juce_module_targets)
        set_target_properties (${module_target} PROPERTIES SYSTEM ON)
    endforeach()

    if (TARGET doctest)
        set_target_properties (doctest PROPERTIES SYSTEM ON)
    endif()
endif()

enable_testing()

# Story 23: the user manual generator (scripts/generate_manual.py) is Python 3
# standard library only. Found once here; imported targets/variables flow down
# to ui/ and tests/.
find_package (Python3 COMPONENTS Interpreter REQUIRED)

add_subdirectory (core)
add_subdirectory (ui)
add_subdirectory (shells/windows)
add_subdirectory (tests)

if (NOT MSVC)
    # JUCE module sources are compiled INTO every consuming target (INTERFACE
    # sources), so they are third-party TUs under our first-party -Werror. A
    # consumer compiles such a source with the source properties set in the
    # CONSUMER's own directory, so the "-w" lands per consumer after the
    # consumers exist (TARGET_DIRECTORY accepts a target name and resolves to
    # its directory). Verified loudly at the first NDK build: juce_gui_basics.cpp
    # tripped -Wunused-function under -Werror.
    get_property (juce_module_targets GLOBAL PROPERTY _juce_module_names)
    foreach (module_target IN LISTS juce_module_targets)
        get_target_property (module_sources ${module_target} INTERFACE_JUCE_MODULE_SOURCES)
        if (module_sources)
            set_source_files_properties (${module_sources}
                TARGET_DIRECTORY gc_core gc_ui gc_ui_tests grid-controller-windows gc_core_tests gc_capture_epic3
                PROPERTIES COMPILE_OPTIONS "-w")
        endif()
    endforeach()
endif()

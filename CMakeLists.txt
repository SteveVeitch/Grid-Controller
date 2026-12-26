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
# Warnings: our own code is /W4 /WX. doctest and the vendored third-party
# headers are marked external so their headers can never trip /WX.
if (MSVC)
    add_compile_options (/W4 /WX /permissive- /fp:precise /external:W0)
else()
    add_compile_options (-Wall -Wextra -Werror -ffp-contract=off)
endif()

include (FetchContent)

FetchContent_Declare (doctest
    GIT_REPOSITORY https://github.com/doctest/doctest.git
    GIT_TAG        v2.4.12
    GIT_SHALLOW    TRUE)

FetchContent_MakeAvailable (doctest)

if (MSVC)
    # Attached form (/external:I<path>) — keeps a path containing spaces as one
    # command-line token for cl.
    add_compile_options ("/external:I${doctest_SOURCE_DIR}")
else()
    # Story 2, AD-7/AD-14: the NDK (clang) build keeps the first-party -Werror, so
    # the fetched third-party tree gets the same treatment the MSVC external block
    # gives it — attached form (-isystem<path>) keeps a path containing spaces as
    # one command-line token for the driver. Settles the story-1 deferred-work
    # ledger item at the first Android configure.
    add_compile_options ("-isystem${doctest_SOURCE_DIR}/doctest")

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

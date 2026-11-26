# Grid Controller — root build (story 1: core/shell skeleton and first sound).
#
# AD-14: one CMake core consumed by thin shells. The Windows shell in
# shells/windows/ consumes the same gc_core sources; the Android shell (story 2)
# will consume the same core through Gradle + CMake — no forked core build logic.

cmake_minimum_required (VERSION 3.28)

project (GridController VERSION 0.1.0 LANGUAGES C CXX)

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
endif()

enable_testing()

add_subdirectory (core)
add_subdirectory (shells/windows)
add_subdirectory (tests)

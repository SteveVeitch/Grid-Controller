# Story 2 — the ANDROID ENTRY POINT (AD-14). The root CMakeLists.txt is not the
# Android entry point; Gradle drives this file through app/build.gradle.kts.
# It consumes the same core/ sources through the same core target definition
# (core/CMakeLists.txt) — no forked core build logic.
#
# Story 49 (Epic 3 P4, D49-b): the shell is a plain shared library of our own
# sources (libgridcontroller.so) with a JNI_OnLoad that caches the JavaVM; no
# toolkit modules are fetched or linked here.
cmake_minimum_required (VERSION 3.28)

project (GridControllerAndroid VERSION 1.0.1 LANGUAGES C CXX)

set (CMAKE_CXX_STANDARD 20)
set (CMAKE_CXX_STANDARD_REQUIRED ON)
set (CMAKE_CXX_EXTENSIONS OFF)

# AD-7: strict IEEE — no fast-math, -ffp-contract=off. This mirrors the root
# CMakeLists' non-MSVC block (MSVC is impossible on this entry point).
add_compile_options (-Wall -Wextra -Werror -ffp-contract=off)

# Story 23: the user manual generator (scripts/generate_manual.py, Python 3 stdlib).
find_package (Python3 COMPONENTS Interpreter REQUIRED)

# The core: the single platform-neutral target, consumed as-is (AD-1/AD-14).
add_subdirectory ("${CMAKE_CURRENT_LIST_DIR}/../../core" gc_core)

# Story 6: the shared ui/ component tree (AD-1) — the pad grid both shells host.
add_subdirectory ("${CMAKE_CURRENT_LIST_DIR}/../../ui" gc_ui)

# Story 49: the Android shell — a plain SHARED library loaded by MainActivity
# (System.loadLibrary ("gridcontroller")). JNI_OnLoad lives in AndroidShell.cpp.
add_library (grid_controller_android SHARED
    AndroidShell.cpp
    AndroidHost.cpp
    AndroidPickers.cpp
    SafBridge.cpp
    SafReadAdapter.cpp
    SafWriteAdapter.cpp
    SafTreeAdapter.cpp
    AppFsAdapter.cpp
    AudioPort.cpp
    AaudioCapturePort.cpp
    AaudioOutputRouteSource.cpp
    PlatformServices.cpp
    AcceptanceScenario.cpp)

set_target_properties (grid_controller_android PROPERTIES OUTPUT_NAME "gridcontroller")

target_link_libraries (grid_controller_android PRIVATE
    gc_core
    gc_ui
    android                 # ANativeWindow, AFontMatcher
    log                     # __android_log_print
    aaudio                  # the hand-written audio adapter
    m)

# 16 KB page-size compatibility (spine stack: NDK r30 defaults to it; stated
# explicitly so a toolchain change can never silently assume 4 KB pages).
target_link_options (grid_controller_android PRIVATE "-Wl,-z,max-page-size=16384")

# Story-3 ledger settle (b): the AppFsAdapter's rename atomicity, exclusive-
# create lock + stale takeover, flush status and remove — proven on the device,
# not just by log lines. A minimal NDK executable linking only gc_core (no JNI,
# no Activity); the owner drives it over adb:
#   adb push <gradle cxx output>/appfs_adapter_tests /data/local/tmp/
#   adb shell /data/local/tmp/appfs_adapter_tests   (exit 0 = all legs pass)
add_executable (appfs_adapter_tests
    AppFsAdapterTests.cpp
    AppFsAdapter.cpp
    AppFsAdapter.h)

target_include_directories (appfs_adapter_tests PRIVATE "${CMAKE_CURRENT_LIST_DIR}/../..")

target_link_libraries (appfs_adapter_tests PRIVATE
    gc_core)

# Story 5: the on-device engine subset (AD-7 cross-platform determinism golden +
# the AD-5 budget-refusal legs), same minimal-NDK-exe pattern, driven over adb:
#   adb push <gradle cxx output>/engine_tests /data/local/tmp/
#   adb shell /data/local/tmp/engine_tests          (exit 0 = all legs pass)
# The scenario lives in tests/EngineScenario.h — the exact code the Windows
# gc_core_tests render.
add_executable (engine_tests
    EngineOnDeviceTests.cpp)

target_include_directories (engine_tests PRIVATE "${CMAKE_CURRENT_LIST_DIR}/../../tests")

target_link_libraries (engine_tests PRIVATE
    gc_core)

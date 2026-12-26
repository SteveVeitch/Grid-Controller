# Story 2 — the ANDROID ENTRY POINT (AD-14). The root CMakeLists.txt is not the
# Android entry point; Gradle drives this file through app/build.gradle.kts.
# It consumes the same core/ sources through the same core target definition
# (core/CMakeLists.txt) — no forked core build logic — and links juce_gui_basics
# for the throwaway spike UI only.
#
# 3.26 floor: the third-party suppression needs the target-level SYSTEM property
# (CMake ≥ 3.25) and set_source_files_properties ... TARGET_DIRECTORY (≥ 3.26).
cmake_minimum_required (VERSION 3.26)

project (GridControllerAndroid VERSION 1.0.1 LANGUAGES C CXX)

option (GC_HOST_SPIKE "Build the story-41 host spike card (off by default)" OFF)

set (CMAKE_CXX_STANDARD 20)
set (CMAKE_CXX_STANDARD_REQUIRED ON)
set (CMAKE_CXX_EXTENSIONS OFF)

# AD-7: strict IEEE — no fast-math, -ffp-contract=off. This mirrors the root
# CMakeLists' non-MSVC block (MSVC is impossible on this entry point).
add_compile_options (-Wall -Wextra -Werror -ffp-contract=off)

include (FetchContent)

set (JUCE_BUILD_EXTRAS   OFF CACHE BOOL "" FORCE)
set (JUCE_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)

FetchContent_Declare (JUCE
    GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
    GIT_TAG        9.0.6        # pinned — architecture spine stack table
    GIT_SHALLOW    TRUE)

FetchContent_MakeAvailable (JUCE)

# Story 23: the user manual generator (scripts/generate_manual.py, Python 3 stdlib).
find_package (Python3 COMPONENTS Interpreter REQUIRED)

# Third-party suppression, mirroring the root CMakeLists: the fetched JUCE tree
# is compiled with system-header treatment so first-party -Werror survives the
# NDK build. A bare -isystem duplicate loses the search-order race against the
# plain -I the module targets emit, so the SYSTEM target property (CMake ≥ 3.25)
# is what actually demotes their INTERFACE include dirs (app/build.gradle.kts
# pins cmake;3.31.6 for this).
add_compile_options ("-isystem${juce_SOURCE_DIR}/modules")

# The core: the single platform-neutral target, consumed as-is (AD-1/AD-14).
add_subdirectory ("${CMAKE_CURRENT_LIST_DIR}/../../core" gc_core)

# Story 6: the shared ui/ component tree (AD-1) — the pad grid both shells host.
add_subdirectory ("${CMAKE_CURRENT_LIST_DIR}/../../ui" gc_ui)

# The Android shell: a shared library the Java bootstrap loads (com.rmsl.juce.Java
# does System.loadLibrary ("juce_jni")). juce_add_gui_app produces a SHARED library
# on Android; its output-name helper deliberately skips Android, so the lib name is
# pinned here.
juce_add_gui_app (grid_controller_android
    PRODUCT_NAME "Grid Controller"
    BUNDLE_ID "uk.steveveitch.gridcontroller"
    COMPANY_NAME "Steve Veitch"
    VERSION ${PROJECT_VERSION}
    NEEDS_WEB_BROWSER FALSE
    NEEDS_CURL FALSE)

set_target_properties (grid_controller_android PROPERTIES OUTPUT_NAME "juce_jni")

target_compile_definitions (grid_controller_android PRIVATE
    JUCE_CORE_INCLUDE_JNI_HELPERS=1
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_APPLICATION_NAME_STRING="$<TARGET_PROPERTY:grid_controller_android,JUCE_PRODUCT_NAME>"
    JUCE_APPLICATION_VERSION_STRING="$<TARGET_PROPERTY:grid_controller_android,JUCE_VERSION>")

target_sources (grid_controller_android PRIVATE
    AppFsAdapter.cpp
    AudioPort.cpp
    AaudioCapturePort.cpp
    AaudioOutputRouteSource.cpp
    PlatformServices.cpp
    SafReadAdapter.cpp
    SafWriteAdapter.cpp
    SafTreeAdapter.h
    SafTreeAdapter.cpp
    AcceptanceScenario.h
    AcceptanceScenario.cpp
    SpikeUi.cpp
    ../common/JuceWindowBridge.h
    ../common/JuceWindowBridge.cpp)

# Story 41 (Epic 3 P1): the host-spike card (OFF in the default build).
if (GC_HOST_SPIKE)
    target_sources (grid_controller_android PRIVATE
        AndroidHost.cpp
        AndroidHost.h)
    target_compile_definitions (grid_controller_android PRIVATE GC_HOST_SPIKE=1)
    target_link_libraries (grid_controller_android PRIVATE
        gc_fw_spike         # story 41: the throwaway host-spike card + Root
        android             # ANativeWindow, AFontMatcher
        log                 # __android_log_print
        m)
else()
    target_compile_definitions (grid_controller_android PRIVATE GC_HOST_SPIKE=0)
endif()

# Story 47: the bridge loads the system fonts through AFontMatcher (libandroid)
# in the default build too.
target_link_libraries (grid_controller_android PRIVATE
    android
    log)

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

target_link_libraries (appfs_adapter_tests PRIVATE
    gc_core
    gc_toolkit_bridge
    juce::juce_core)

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
    gc_core
    gc_toolkit_bridge
    juce::juce_core)

# JUCE module sources are compiled INTO every consuming target (INTERFACE
# sources), so the first-party -Wall -Wextra -Werror above also hits them —
# third-party warnings must be suppressed at source level too (verified loudly
# at the first build: juce_gui_basics.cpp tripped -Wunused-function under
# -Werror). A consumer compiles such a source with the source properties set in
# the CONSUMER's own directory, so the "-w" lands per consumer after the
# consumers exist (TARGET_DIRECTORY accepts a target name and resolves to its
# directory).
get_property (juce_module_targets GLOBAL PROPERTY _juce_module_names)
foreach (module_target IN LISTS juce_module_targets)
    set_target_properties (${module_target} PROPERTIES SYSTEM ON)

    get_target_property (module_sources ${module_target} INTERFACE_JUCE_MODULE_SOURCES)
    if (module_sources)
        set_source_files_properties (${module_sources}
            TARGET_DIRECTORY gc_core gc_ui grid_controller_android appfs_adapter_tests engine_tests
            PROPERTIES COMPILE_OPTIONS "-w")
    endif()
endforeach()

target_link_libraries (grid_controller_android PRIVATE
    gc_core
    gc_ui                   # the shared ui/fw component tree (story 47 migration)
    juce::juce_gui_basics   # the shell window until story 49 (plus the bridge)
    juce::juce_audio_basics # the audio port headers (story 44: no longer transitive from gc_core)
    aaudio)                 # the hand-written audio adapter (no juce_audio_devices)

if (GC_HOST_SPIKE)
    target_link_libraries (grid_controller_android PRIVATE
        gc_fw_spike         # story 41: the throwaway host-spike card + Root
        android             # ANativeWindow, AFontMatcher
        log                 # __android_log_print
        m)
endif()

# 16 KB page-size compatibility (spine stack: NDK r30 defaults to it; stated
# explicitly so a toolchain change can never silently assume 4 KB pages).
target_link_options (grid_controller_android PRIVATE "-Wl,-z,max-page-size=16384")

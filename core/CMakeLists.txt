# gc_core — the single platform-neutral core target (AD-1 / AD-14).
#
# Headless JUCE modules only: no juce_audio_devices, no GUI, and no platform path
# APIs or WASAPI headers inside core/ — platform code lives only in the shells.

add_library (gc_core STATIC
    Constants.h
    io/PortStatus.h
    io/IAudioIoPort.h
    io/IFileAccessPort.h
    io/IPlatformServicesPort.h
    io/ThreadRoles.h
    io/TestToneSource.h
    io/TestToneSource.cpp
    project/ProjectDoc.h
    project/AtomicFile.h
    project/LibraryIndex.h
    project/LibraryIndex.cpp
    project/Container.h
    project/Container.cpp
    project/ProjectController.h
    project/ProjectController.cpp
    undo/UndoCommand.h
    undo/QuiescenceGate.h
    undo/DocCommands.h
    undo/UndoStack.h)

# Consumers include core headers as "io/IAudioIoPort.h" / "Constants.h".
target_include_directories (gc_core PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")

# juce_core + juce_audio_basics are the only JUCE modules the core may use.
target_link_libraries (gc_core
    PUBLIC
        juce::juce_core
        juce::juce_audio_basics
        juce::juce_recommended_config_flags)

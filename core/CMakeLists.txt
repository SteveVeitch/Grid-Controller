# gc_core — the single platform-neutral core target (AD-1 / AD-14).
#
# Headless JUCE modules only: no juce_audio_devices, no GUI, and no platform path
# APIs or WASAPI headers inside core/ — platform code lives only in the shells.

add_library (gc_core STATIC
    Constants.h
    MathOps.h
    ToolkitTextBridge.h
    base/String.h
    base/String.cpp
    base/Array.h
    base/StringArray.h
    base/StringArray.cpp
    base/Path.h
    base/Path.cpp
    base/Time.h
    base/Time.cpp
    base/AudioBuffer.h
    base/Math.h
    base/Math.cpp
    dsp/Effects.h
    dsp/Effects.cpp
    io/PortStatus.h
    io/IAudioIoPort.h
    io/IAudioCapturePort.h
    io/IFileAccessPort.h
    io/IPlatformServicesPort.h
    io/ThreadRoles.h
    io/TestToneSource.h
    io/TestToneSource.cpp
    io/AuditionSource.h
    io/AuditionSource.cpp
    io/CaptureRecorder.h
    io/CaptureRecorder.cpp
    project/ProjectDoc.h
    project/PatternStepOrder.h
    project/PatternFile.h
    project/PatternFile.cpp
    project/AtomicFile.h
    project/GuardedDecode.h
    project/GuardedDecode.cpp
    project/LibraryIndex.h
    project/LibraryIndex.cpp
    project/Importer.h
    project/Importer.cpp
    project/PackImporter.h
    project/PackImporter.cpp
    project/Container.h
    project/Container.cpp
    project/ProjectController.h
    project/ProjectController.cpp
    export/MixdownExporter.h
    export/MixdownExporter.cpp
    undo/UndoCommand.h
    undo/QuiescenceGate.h
    undo/DocCommands.h
    undo/DocCommandsSupport.h
    undo/DocCommandsTransport.h
    undo/DocCommandsPattern.h
    undo/DocCommandsRecord.h
    undo/DocCommandsMixer.h
    undo/DocCommandsTrack.h
    undo/DocCommandsLibrary.h
    undo/DocCommandsProgram.h
    undo/DocCommandsClip.h
    undo/DocCommandsRegion.h
    undo/DocCommandFactory.h
    undo/DocCommandFactory.cpp
    undo/UndoStack.h
    seq/Sequencer.h
    seq/Sequencer.cpp
    seq/StepPresets.h
    seq/StepPresets.cpp
    engine/SpscQueue.h
    engine/EngineCommands.h
    engine/EngineSnapshot.h
    engine/Telemetry.h
    engine/SamplePool.h
    engine/SamplePool.cpp
    engine/VoicePool.h
    engine/VoicePool.cpp
    engine/MixerGraph.h
    engine/MixerGraph.cpp
    engine/Transport.h
    engine/Transport.cpp
    engine/TrackStreamer.h
    engine/TrackStreamer.cpp
    engine/Engine.h
    engine/EngineInternal.h
    engine/Engine.cpp
    engine/EngineApply.cpp)

# Consumers include core headers as "io/IAudioIoPort.h" / "Constants.h".
target_include_directories (gc_core PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")

# Epic 3 / story 42: core/base/ is the project's own basic types (String, Array,
# StringArray, Path, Time, AudioBuffer, Math). The toolkit stays linked only for
# the types stories 43-44 replace (var, JSON, XML, zip, audio readers, SHA256);
# ToolkitTextBridge.h is the one transitional conversion point and is deleted
# with the last of them.
# juce_core + juce_audio_basics are the only JUCE modules the core may use.
# Story 4 adds juce_audio_formats (the bounded defensive import/audition decode —
# headless, juce_core/juce_audio_basics-only deps) and juce_cryptography (the
# AD-9 SHA-256 content hash); still no juce_audio_devices, no GUI, and no
# platform path APIs inside core/ — platform code lives only in the shells.
target_link_libraries (gc_core
    PUBLIC
        juce::juce_core
        juce::juce_audio_basics
        juce::juce_audio_formats
        juce::juce_cryptography
        juce::juce_recommended_config_flags)

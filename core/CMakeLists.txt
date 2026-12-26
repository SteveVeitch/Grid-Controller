# gc_core - the single platform-neutral core target (AD-1 / AD-14).
#
# Story 44 (Epic 3): the core links no toolkit module. Core code is the
# project's own C++20 (core/base/, core/project/, engine, dsp, seq, undo) plus
# the two vendored permissive libraries (miniz, minimp3) and algorithm code.



get_filename_component (gc_repo_root "${CMAKE_CURRENT_SOURCE_DIR}/.." ABSOLUTE)

add_library (gc_core STATIC
    Constants.h
    MathOps.h
    base/String.h
    base/String.cpp
    base/Array.h
    base/StringArray.h
    base/StringArray.cpp
    base/Variant.h
    base/Variant.cpp
    base/Json.h
    base/Json.cpp
    base/Path.h
    base/Path.cpp
    base/Time.h
    base/Time.cpp
    base/AudioBuffer.h
    base/Math.h
    base/Math.cpp
    base/Hash.h
    base/Hash.cpp
    base/Utf8.h
    base/Utf8.cpp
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
    project/Resampler.h
    project/audio/AudioReader.h
    project/audio/WavReader.h
    project/audio/WavReader.cpp
    project/audio/AiffReader.h
    project/audio/AiffReader.cpp
    project/audio/Mp3Reader.h
    project/audio/Mp3Reader.cpp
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
    project/Xml.h
    project/Xml.cpp
    project/Zip.h
    project/Zip.cpp
    "${gc_repo_root}/third_party/miniz/miniz.c"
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

# Story 43 (Epic 3): miniz (MIT, vendored amalgamation under third_party/miniz/)
# is the zip reader/writer behind project/Zip.cpp. Third-party code: its header
# is a system include and its single C translation unit builds without warnings.
target_compile_definitions (gc_core PRIVATE MINIZ_NO_STDIO=1 MINIZ_NO_ZLIB_COMPATIBLE_NAMES=1)
if (MSVC)
    target_compile_options (gc_core PRIVATE "/external:I${gc_repo_root}/third_party/miniz")
    set_source_files_properties ("${gc_repo_root}/third_party/miniz/miniz.c" PROPERTIES COMPILE_OPTIONS "/W0")
else()
    target_compile_options (gc_core PRIVATE "-isystem${gc_repo_root}/third_party/miniz")
    set_source_files_properties ("${gc_repo_root}/third_party/miniz/miniz.c" PROPERTIES COMPILE_OPTIONS "-w")
endif()

# Story 44 (Epic 3): minimp3 (CC0 / public domain, single header under
# third_party/minimp3/) is the MP3 decoder behind project/audio/Mp3Reader.cpp.
# Third-party code: the header is a system include; the implementation is
# enabled in that one translation unit with float output.
target_compile_definitions (gc_core PRIVATE MINIMP3_FLOAT_OUTPUT=1)
if (MSVC)
    target_compile_options (gc_core PRIVATE "/external:I${gc_repo_root}/third_party/minimp3")
else()
    target_compile_options (gc_core PRIVATE "-isystem${gc_repo_root}/third_party/minimp3")
endif()

# Epic 3 / stories 42-44: the core is the project's own code - core/base/
# (String, Array, StringArray, var/DynamicObject, Json, Path, Time, AudioBuffer,
# Math, SHA256, Utf8), the own XML and zip (miniz) code, the own WAV/AIFF/MP3
# readers (minimp3), the own Catmull-Rom resampler, engine, dsp, seq and undo.
# No toolkit module is linked here; no platform path APIs live inside core/ -
# platform code lives only in the shells.

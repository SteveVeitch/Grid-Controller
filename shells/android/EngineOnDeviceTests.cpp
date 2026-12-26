// Story 5 — the on-device engine tests (the AD-7 cross-platform proof subset).
// A minimal NDK executable built by the Android shell's CMake and driven over
// adb, in exactly the appfs_adapter_tests pattern:
//
//   adb push <gradle cxx output>/engine_tests /data/local/tmp/
//   adb shell chmod 755 /data/local/tmp/engine_tests
//   adb shell /data/local/tmp/engine_tests      (exit 0 = all legs pass)
//
// It links only gc_core (no JNI, no Activity) and runs the SAME deterministic
// scenario the Windows gc_core_tests render (tests/EngineScenario.h): identical
// pool PCM, identical trigger/transport sequences, pulled buffer-for-buffer
// through the same Engine::processAudio. The rendered output must hash to the
// pinned golden — bit-identity with the Windows run is the story's acceptance
// criterion (a differing hash means the build is wrong, AD-7).
//
// The budget-refusal subset proves the AD-5 discipline on ARM64: 64 active
// voices refuse the next hit with a visible telemetry reason and every active
// voice is unaffected.
//
// Story 6: the pad-ingress/mute-mask subset joins the same executable —
// pad assignment through the doc channel, the model-stamped capture (the
// consuming boundary → delta 0), the RT playing mask, and the mute cut/drop
// with its telemetry masks (AD-22/AD-23/AD-24 on ARM64).

#include <juce_core/juce_core.h>

#include <cstdio>
#include <cstring>

#include "Constants.h"
#include "EngineScenario.h"
#include "engine/Engine.h"
#include "io/IPlatformServicesPort.h"
#include "project/ProjectController.h"
#include "undo/DocCommands.h"
#include "base/String.h"
#include "base/AudioBuffer.h"
#include "ToolkitTextBridge.h"

namespace
{
using gc::core::engine::EngineTelemetryFrame;
using gc::core::engine::RtTelemetryFrame;

int legsRun = 0;
int legsFailed = 0;

void leg (bool ok, const char* name, const gc::String& detail = {})
{
    ++legsRun;
    if (ok)
        std::printf ("PASS %s\n", name);
    else
    {
        ++legsFailed;
        std::printf ("FAIL %s: %s\n", name, detail.toRawUTF8());
    }
    std::fflush (stdout);
}

// A stdout log recorder: the scenario only touches appData (a logical string —
// no platform paths exist under MemoryFs).
class StdoutServices final : public gc::core::io::IPlatformServicesPort
{
public:
    void log (gc::core::io::LogSeverity, const gc::String& message) override
    {
        std::printf ("LOG %s\n", message.toRawUTF8());
        std::fflush (stdout);
    }

    [[nodiscard]] gc::String appDataDirectory() const override { return "appdata"; }
};

//==============================================================================
// Story 6 pad legs: the same pull-driver shape as the Windows gc_core_tests
// pad cases, on ARM64. A hydrated asset, a pad assigned through the engine's
// doc-command channel, hits through the one ingress port stamped from the
// consuming boundary, the RT playing mask, and the mute cut/drop (AD-22/23/24).
//==============================================================================
void runPadLegs (gc::core::io::IPlatformServicesPort& services)
{
    using gc::core::engine::Engine;
    using gc::core::engine::EngineTelemetryFrame;
    using gc::core::engine::RtTelemetryFrame;

    gc::testsupport::MemoryFs fs;
    const auto wavBytes = gc::testsupport::makeScenarioWavBytes();
    const auto hashHex = gc::fromToolkitText (juce::SHA256 (wavBytes.data(), wavBytes.size()).toHexString().toLowerCase());
    const auto storeDirectory = gc::core::project::ProjectController::libraryStoreDirectoryFor (services);
    if (! gc::core::project::writeAtomically (fs, gc::toolkitFullPath (gc::toolkitFile (storeDirectory).getChildFile (gc::toolkitText (hashHex))),
                                              wavBytes.data(), wavBytes.size()).ok)
    {
        leg (false, "pad legs: fixture write", "the blob fixture could not be written");
        return;
    }

    gc::core::project::ProjectController controller (fs, services);
    if (! controller.create ("pad-legs.gcp").ok)
    {
        leg (false, "pad legs: project create", "the controller refused to create the project");
        return;
    }

    // The engine lives on the HEAP: the snapshot's triple buffer carries the
    // sequencer's resolved-event window (story 9), and a stack local of that
    // size does not belong on the on-device test thread's stack (the
    // deterministic scenario and both shells' smokes made the same change).
    auto engine = std::make_unique<Engine> (controller, fs, services);
    gc::core::project::Track kick;
    kick.id = 1;
    kick.name = "Kick";
    gc::core::project::PadProgram pad0Program;
    pad0Program.bank = 0;
    pad0Program.pad = 0;
    gc::core::project::PadLayer pad0Layer;
    pad0Layer.hashHex = hashHex;
    pad0Program.layers.push_back (pad0Layer);
    if (! engine->executeDocCommand (std::make_unique<gc::core::undo::AddTrackCommand> (kick)).ok
        || ! engine->executeDocCommand (std::make_unique<gc::core::undo::AddAssetCommand> (
               gc::core::project::AssetRef { hashHex })).ok
        || ! engine->executeDocCommand (std::make_unique<gc::core::undo::SetPadProgramCommand> (
               0, 0, gc::core::undo::SetPadProgramCommand::Slot {},
               gc::core::undo::SetPadProgramCommand::Slot { true, pad0Program })).ok)
    {
        leg (false, "pad legs: doc commands", "a doc command was refused");
        return;
    }
    engine->runEngineLoopOnce();   // strips built, the asset hydrated, published

    constexpr int frames = 256;
    const auto pull = [&] (std::int64_t streamPosition)
    {
        gc::AudioBuffer<float> buffer (2, frames);
        engine->processAudio (buffer, streamPosition);
    };

    // 1. The assigned pad's hit enters through the ingress port with the
    //    capture stamp at the consuming boundary (delta 0) and plays (RT mask).
    if (! engine->triggerSample (hashHex, gc::core::kNoTrackId, gc::core::kDefaultCaptureVelocity, 0, 0).ok)
    {
        leg (false, "pad legs: ingress push", "the pad hit was refused");
        return;
    }
    pull (0);
    RtTelemetryFrame rt;
    leg (engine->readRtTelemetry (rt) && rt.padActiveMask.test (0) && rt.activeVoices == 1
             && rt.lastTriggerPadId == 0 && rt.lastTriggerDeltaSamples == 0,
         "assigned pad hit plays through the ingress (RT mask, delta 0)",
         "activeVoices " + gc::String (rt.activeVoices) + ", mask bit " + gc::String (rt.padActiveMask.test (0) ? 1 : 0)
             + ", delta " + gc::String ((std::int64_t) rt.lastTriggerDeltaSamples));

    // 2. The mute command (explicit target end-state) cuts the voice at the
    //    next buffer boundary and blocks the next hit, by design.
    if (! engine->setPadMute (0, true).ok)
    {
        leg (false, "pad legs: mute command", "the mute command was refused");
        return;
    }
    engine->runEngineLoopOnce();   // publishes the mask into the snapshot
    pull (frames);
    leg (engine->readRtTelemetry (rt) && ! rt.padActiveMask.test (0) && rt.activeVoices == 0,
         "muted pad's voice cuts at the next buffer",
         "activeVoices " + gc::String (rt.activeVoices) + ", mask bit " + gc::String (rt.padActiveMask.test (0) ? 1 : 0));

    if (! engine->triggerSample (hashHex, gc::core::kNoTrackId, gc::core::kDefaultCaptureVelocity, 0, 2 * frames).ok)
    {
        leg (false, "pad legs: muted ingress push", "the muted pad's hit was refused");
        return;
    }
    pull (2 * frames);
    leg (engine->readRtTelemetry (rt) && rt.activeVoices == 0 && ! rt.padActiveMask.test (0),
         "a hit on the muted pad is dropped by design",
         "activeVoices " + gc::String (rt.activeVoices));

    EngineTelemetryFrame engineFrame;
    leg (engine->readEngineTelemetry (engineFrame) && engineFrame.padMuteMask.test (0),
         "the mute flag is visible in the engine telemetry mask",
         "mute mask bit " + gc::String (engineFrame.padMuteMask.test (0) ? 1 : 0));

    // 3. Unmute restores triggering.
    if (! engine->setPadMute (0, false).ok)
    {
        leg (false, "pad legs: unmute command", "the unmute command was refused");
        return;
    }
    engine->runEngineLoopOnce();
    if (! engine->triggerSample (hashHex, gc::core::kNoTrackId, gc::core::kDefaultCaptureVelocity, 0, 3 * frames).ok)
    {
        leg (false, "pad legs: unmuted ingress push", "the unmuted pad's hit was refused");
        return;
    }
    pull (3 * frames);
    leg (engine->readRtTelemetry (rt) && rt.padActiveMask.test (0) && rt.activeVoices == 1,
         "unmute restores triggering",
         "activeVoices " + gc::String (rt.activeVoices) + ", mask bit " + gc::String (rt.padActiveMask.test (0) ? 1 : 0));

    // 4. Out-of-range pad ids refuse visibly at both ports.
    leg (! engine->triggerSample (hashHex, gc::core::kNoTrackId, gc::core::kDefaultCaptureVelocity, gc::core::kPadCount, 0).ok
             && ! engine->setPadMute (gc::core::kPadCount, true).ok,
         "out-of-range pad ids refuse visibly",
         "the ports accepted an out-of-range pad id");
}

//==============================================================================
// Story 7 program legs: the layered RT proof on ARM64 — the velocity-band
// selection (one voice per matching layer), the choke cut within one buffer
// (AD-18), and the mute-group drop/cut (AD-22/24). The same pull-driver shape
// as the Windows gc_core_tests program cases.
//==============================================================================
void runProgramLegs (gc::core::io::IPlatformServicesPort& services)
{
    using gc::core::engine::Engine;
    using gc::core::engine::RtTelemetryFrame;
    using gc::core::project::PadLayer;
    using gc::core::project::PadProgram;

    gc::testsupport::MemoryFs fs;
    const auto wavBytes = gc::testsupport::makeScenarioWavBytes();
    const auto hashHex = gc::fromToolkitText (juce::SHA256 (wavBytes.data(), wavBytes.size()).toHexString().toLowerCase());
    const auto storeDirectory = gc::core::project::ProjectController::libraryStoreDirectoryFor (services);
    if (! gc::core::project::writeAtomically (fs, gc::toolkitFullPath (gc::toolkitFile (storeDirectory).getChildFile (gc::toolkitText (hashHex))),
                                              wavBytes.data(), wavBytes.size()).ok)
    {
        leg (false, "program legs: fixture write", "the blob fixture could not be written");
        return;
    }

    gc::core::project::ProjectController controller (fs, services);
    if (! controller.create ("program-legs.gcp").ok)
    {
        leg (false, "program legs: project create", "the controller refused to create the project");
        return;
    }

    // The heap discipline (see the pad legs above): the snapshot's window does
    // not belong on the test thread's stack.
    auto engine = std::make_unique<Engine> (controller, fs, services);
    gc::core::project::Track kick;
    kick.id = 1;
    kick.name = "Kick";

    const auto addProgram = [&] (int bank, int pad, int layers, int level, int bandLow, int bandHigh,
                                 int chokeGroup, int muteGroup)
    {
        PadProgram program;
        program.bank = bank;
        program.pad = pad;
        for (int i = 0; i < layers; ++i)
        {
            PadLayer layer;
            layer.hashHex = hashHex;
            layer.level = level;
            layer.bandLow = bandLow;
            layer.bandHigh = bandHigh;
            layer.chokeGroup = chokeGroup;
            layer.muteGroup = muteGroup;
            layer.envReleaseMs = 0;   // no release tail: the legs count voices exactly
            program.layers.push_back (layer);
        }
        return engine->executeDocCommand (
            std::make_unique<gc::core::undo::SetPadProgramCommand> (bank, pad,
                gc::core::undo::SetPadProgramCommand::Slot {},
                gc::core::undo::SetPadProgramCommand::Slot { true, program }));
    };

    // Pad 0's three layers share choke group 1 with pads 1 and 2 (the hat pair
    // the choke leg cuts).
    if (! engine->executeDocCommand (std::make_unique<gc::core::undo::AddTrackCommand> (kick)).ok
        || ! engine->executeDocCommand (std::make_unique<gc::core::undo::AddAssetCommand> (
               gc::core::project::AssetRef { hashHex })).ok
        || ! addProgram (0, 0, 3, 1000, 1, 127, 1, 0).ok          // pad 0: three stacked layers, group 1
        || ! addProgram (0, 1, 1, 1000, 1, 127, 1, 0).ok          // pad 1: one layer, choke group 1
        || ! addProgram (0, 2, 1, 1000, 1, 127, 1, 0).ok          // pad 2: choke group 1
        || ! addProgram (0, 3, 1, 1000, 1, 127, 0, 2).ok)         // pad 3: mute group 2
    {
        leg (false, "program legs: doc commands", "a doc command was refused");
        return;
    }
    engine->runEngineLoopOnce();

    constexpr int frames = 256;
    const auto pull = [&] (std::int64_t streamPosition)
    {
        gc::AudioBuffer<float> buffer (2, frames);
        engine->processAudio (buffer, streamPosition);
    };
    // Ring out whatever is sounding (the one-shot is 24000 samples ≈ 94
    // buffers) so each leg reads the RT state fresh.
    const auto ringOut = [&] (std::int64_t& stream)
    {
        for (int i = 0; i < 96; ++i)
        {
            pull (stream);
            stream += frames;
        }
    };

    RtTelemetryFrame rt;
    std::int64_t stream = 0;

    // 1. The layered hit: three band-matching layers, three voices.
    if (! engine->triggerSample (hashHex, gc::core::kNoTrackId, gc::core::kDefaultCaptureVelocity, 0, 0).ok)
    {
        leg (false, "program legs: layered ingress push", "the hit was refused");
        return;
    }
    pull (0);
    stream = frames;
    leg (engine->readRtTelemetry (rt) && rt.activeVoices == 3 && rt.padActiveMask.test (0),
         "a three-layer hit starts one voice per layer",
         "activeVoices " + gc::String (rt.activeVoices));

    // 2. The choke cut: pad 1 (group 1) triggers; pad 0's three voices cut
    //    within the buffer and pad 1 starts (AD-18).
    if (! engine->triggerSample (hashHex, gc::core::kNoTrackId, gc::core::kDefaultCaptureVelocity, 1, stream).ok)
    {
        leg (false, "program legs: choke ingress push", "the hit was refused");
        return;
    }
    pull (stream);
    stream += frames;
    leg (engine->readRtTelemetry (rt) && rt.activeVoices == 1 && ! rt.padActiveMask.test (0) && rt.padActiveMask.test (1),
         "a choke-group trigger cuts the sounding voices within one buffer",
         "activeVoices " + gc::String (rt.activeVoices) + ", pad0 bit "
             + gc::String (rt.padActiveMask.test (0) ? 1 : 0) + ", pad1 bit "
             + gc::String (rt.padActiveMask.test (1) ? 1 : 0));

    ringOut (stream);

    // 3. The mute group: pad 3's hit is dropped while group 2 is active;
    //    disabling restores hits (a cut voice is never resurrected).
    if (! engine->setMuteGroup (2, true).ok)
    {
        leg (false, "program legs: mute-group command", "the command was refused");
        return;
    }
    engine->runEngineLoopOnce();
    if (! engine->triggerSample (hashHex, gc::core::kNoTrackId, gc::core::kDefaultCaptureVelocity, 3, stream).ok)
    {
        leg (false, "program legs: muted ingress push", "the hit was refused");
        return;
    }
    pull (stream);
    stream += frames;
    leg (engine->readRtTelemetry (rt) && rt.activeVoices == 0,
         "a hit on a mute-group member pad is dropped by design",
         "activeVoices " + gc::String (rt.activeVoices));

    if (! engine->setMuteGroup (2, false).ok)
    {
        leg (false, "program legs: unmute command", "the command was refused");
        return;
    }
    engine->runEngineLoopOnce();
    if (! engine->triggerSample (hashHex, gc::core::kNoTrackId, gc::core::kDefaultCaptureVelocity, 3, stream).ok)
    {
        leg (false, "program legs: unmuted ingress push", "the hit was refused");
        return;
    }
    pull (stream);
    stream += frames;
    leg (engine->readRtTelemetry (rt) && rt.activeVoices == 1 && rt.padActiveMask.test (3),
         "disabling a mute group never resurrects; fresh hits play",
         "activeVoices " + gc::String (rt.activeVoices) + ", mask bit "
             + gc::String (rt.padActiveMask.test (3) ? 1 : 0));
}
} // namespace

int main()
{
    StdoutServices services;

    // The full scripted scenario: pool hydration from the shared WAV fixture,
    // transport play/stop/locate, metronome under the re-derived grid, a mixer
    // and a tempo command mid-play, and the 64-voice budget refusal.
    const auto result = gc::testsupport::runDeterministicScenario (services);

    leg (result.interleaved.size() > 0, "scenario rendered",
         "the scenario produced no output (a setup leg failed; see the LOG lines)");

    // AD-7: bit-identity with the pinned Windows run.
    leg (result.hash == gc::testsupport::kGoldenScenarioHash, "determinism golden (bit-identical with Windows)",
         "hash " + gc::String::toHexString ((std::int64_t) result.hash)
             + " != golden " + gc::String::toHexString ((std::int64_t) gc::testsupport::kGoldenScenarioHash));

    // AD-5: the budget refusal is visible in telemetry and every voice continued.
    leg (result.rtAfterBudget.refusal.code == gc::core::engine::RefusalCode::voiceBudgetExhausted
             && result.rtAfterBudget.refusal.stamp > 0,
         "voice budget refusal visible", "no voiceBudgetExhausted refusal in telemetry");
    leg (result.rtAfterBudget.activeVoices == gc::core::kMaxVoices
             && result.rtAfterBudget.maxVoicesSeen == gc::core::kMaxVoices,
         "all 64 voices unaffected", "active voices "
             + gc::String (result.rtAfterBudget.activeVoices) + "/"
             + gc::String (result.rtAfterBudget.maxVoicesSeen));

    // Story 6: the scenario's triggers all carry capture = consuming boundary,
    // and they are hash-level hits (padId -1), which never publish the
    // measured-delta channel (triage #9) — so the channel still reads its
    // "no pad hit yet" initial state: pad id -1, delta 0. A polluted channel
    // (a hash hit stomping the last pad hit's number) would show here.
    leg (result.rtAfterBudget.lastTriggerDeltaSamples == 0 && result.rtAfterBudget.lastTriggerPadId == -1,
         "hash-level scenario hits leave the measured-delta channel unpolluted",
         "delta " + gc::String ((std::int64_t) result.rtAfterBudget.lastTriggerDeltaSamples)
             + " for pad id " + gc::String (result.rtAfterBudget.lastTriggerPadId));

    // AD-4: stop preserves the position; the playhead is the derivation.
    leg (result.playheadAtStop == 21000 + 48 * 256, "stop preserves position",
         "playhead at stop " + gc::String ((std::int64_t) result.playheadAtStop)
             + " != " + gc::String (21000 + 48 * 256));
    leg (result.playheadAtEnd == 59000 + (56 - 50) * 256, "playhead is the sample-position derivation",
         "final playhead " + gc::String ((std::int64_t) result.playheadAtEnd)
             + " != " + gc::String (59000 + (56 - 50) * 256));

    //==========================================================================
    // Story 6 pad legs (the pad-ingress/mute-mask subset, ARM64).
    //==========================================================================
    runPadLegs (services);

    //==========================================================================
    // Story 7 program legs (the layered/choke/mute subset, ARM64).
    //==========================================================================
    runProgramLegs (services);

    //==========================================================================
    // Story 16 (CAP-13/AD-16): the cross-platform EXPORT golden — the shared
    // export scenario rendered through the exporter's own engine; the whole WAV
    // file must hash to the pinned Windows value at both declared rates (AD-7).
    //==========================================================================
    {
        const auto exported = gc::testsupport::runExportScenario (services);
        leg (exported.ok, "export scenario rendered (24-bit/48 kHz)",
             "the exporter refused (see the LOG lines)");
        leg (exported.hash == gc::testsupport::kGoldenExportHash,
             "export golden (bit-identical with Windows)",
             "hash " + gc::String::toHexString ((std::int64_t) exported.hash) + " != golden "
                 + gc::String::toHexString ((std::int64_t) gc::testsupport::kGoldenExportHash));

        const auto exported441 = gc::testsupport::runExportScenario (services, gc::core::kExportRate44100);
        leg (exported441.ok, "export scenario rendered (24-bit/44.1 kHz)",
             "the exporter refused the declared-rate conversion");
        leg (exported441.hash == gc::testsupport::kGoldenExportHash44100,
             "export golden at 44.1 kHz (bit-identical with Windows)",
             "hash " + gc::String::toHexString ((std::int64_t) exported441.hash) + " != golden "
                 + gc::String::toHexString ((std::int64_t) gc::testsupport::kGoldenExportHash44100));
    }

    std::printf ("%d legs, %d failed\n", legsRun, legsFailed);
    std::fflush (stdout);
    return legsFailed == 0 ? 0 : 1;
}

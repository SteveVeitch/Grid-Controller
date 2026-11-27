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

#include <juce_core/juce_core.h>

#include <cstdio>
#include <cstring>

#include "Constants.h"
#include "EngineScenario.h"
#include "engine/Engine.h"
#include "io/IPlatformServicesPort.h"

namespace
{
using gc::core::engine::EngineTelemetryFrame;
using gc::core::engine::RtTelemetryFrame;

int legsRun = 0;
int legsFailed = 0;

void leg (bool ok, const char* name, const juce::String& detail = {})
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
    void log (gc::core::io::LogSeverity, const juce::String& message) override
    {
        std::printf ("LOG %s\n", message.toRawUTF8());
        std::fflush (stdout);
    }

    [[nodiscard]] juce::String appDataDirectory() const override { return "appdata"; }
};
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
         "hash " + juce::String::toHexString ((juce::int64) result.hash)
             + " != golden " + juce::String::toHexString ((juce::int64) gc::testsupport::kGoldenScenarioHash));

    // AD-5: the budget refusal is visible in telemetry and every voice continued.
    leg (result.rtAfterBudget.refusal.code == gc::core::engine::RefusalCode::voiceBudgetExhausted
             && result.rtAfterBudget.refusal.stamp > 0,
         "voice budget refusal visible", "no voiceBudgetExhausted refusal in telemetry");
    leg (result.rtAfterBudget.activeVoices == gc::core::kMaxVoices
             && result.rtAfterBudget.maxVoicesSeen == gc::core::kMaxVoices,
         "all 64 voices unaffected", "active voices "
             + juce::String (result.rtAfterBudget.activeVoices) + "/"
             + juce::String (result.rtAfterBudget.maxVoicesSeen));

    // AD-4: stop preserves the position; the playhead is the derivation.
    leg (result.playheadAtStop == 21000 + 48 * 256, "stop preserves position",
         "playhead at stop " + juce::String ((juce::int64) result.playheadAtStop)
             + " != " + juce::String (21000 + 48 * 256));
    leg (result.playheadAtEnd == 59000 + (56 - 50) * 256, "playhead is the sample-position derivation",
         "final playhead " + juce::String ((juce::int64) result.playheadAtEnd)
             + " != " + juce::String (59000 + (56 - 50) * 256));

    std::printf ("%d legs, %d failed\n", legsRun, legsFailed);
    std::fflush (stdout);
    return legsFailed == 0 ? 0 : 1;
}

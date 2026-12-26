#pragma once

#include <juce_core/juce_core.h>

#include "io/IPlatformServicesPort.h"
#include "base/String.h"

namespace gc::shell::android
{
// Platform services adapter — the Android implementation of the core's
// platform-services port (story 1: the Windows shell's ConsolePlatformServices
// is the pattern to mirror).
//
// log(): visible diagnostics leave the process through logcat under the
// "GridController" tag, so `adb logcat -s GridController` shows every mode/
// rate/buffer report, fallback warning and refusal (AD-13/AD-12: visible, never
// silent). AD-3: never call this from the RT audio callback — the core only
// ever calls the port off-RT, and __android_log_print is safe on any thread.
class AndroidPlatformServices final : public gc::core::io::IPlatformServicesPort
{
public:
    void log (gc::core::io::LogSeverity severity, const gc::String& message) override;

    // App-scoped data directory, expressed as a logical path for IFileAccessPort
    // (AD-11 — no absolute paths inside the core). JUCE maps
    // File::userApplicationDataDirectory to the app-scoped dir on Android, via
    // the Application context com.rmsl.juce.JuceApp captured at process start.
    [[nodiscard]] gc::String appDataDirectory() const override;
};
} // namespace gc::shell::android

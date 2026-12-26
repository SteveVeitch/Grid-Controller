#pragma once

#include <jni.h>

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
    // (AD-11 — no absolute paths inside the core). Story 49: read once from
    // ApplicationInfo.dataDir (the directory the old toolkit mapped
    // userApplicationDataDirectory to), cached at shell start.
    [[nodiscard]] gc::String appDataDirectory() const override;
};

// Reads ApplicationInfo.dataDir from the Application context into the process
// cache; called once from shellMain().
void cacheAppDataDirectory (JNIEnv* env, jobject applicationContext) noexcept;
} // namespace gc::shell::android

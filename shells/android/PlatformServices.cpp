#include "PlatformServices.h"

#include <android/log.h>

namespace gc::shell::android
{
using gc::core::io::LogSeverity;

void AndroidPlatformServices::log (LogSeverity severity, const juce::String& message)
{
    const android_LogPriority priority = severity == LogSeverity::error   ? ANDROID_LOG_ERROR
                                       : severity == LogSeverity::warning ? ANDROID_LOG_WARN
                                                                          : ANDROID_LOG_INFO;
    __android_log_print (priority, "GridController", "%s", message.toRawUTF8());
}

juce::String AndroidPlatformServices::appDataDirectory() const
{
    return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory).getFullPathName();
}
} // namespace gc::shell::android

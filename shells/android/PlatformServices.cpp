#include "PlatformServices.h"

#include <android/log.h>
#include "base/String.h"
#include "ToolkitTextBridge.h"

namespace gc::shell::android
{
using gc::core::io::LogSeverity;

void AndroidPlatformServices::log (LogSeverity severity, const gc::String& message)
{
    const android_LogPriority priority = severity == LogSeverity::error   ? ANDROID_LOG_ERROR
                                       : severity == LogSeverity::warning ? ANDROID_LOG_WARN
                                                                          : ANDROID_LOG_INFO;
    __android_log_print (priority, "GridController", "%s", message.toRawUTF8());
}

gc::String AndroidPlatformServices::appDataDirectory() const
{
    return fromToolkitText (juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory).getFullPathName());
}
} // namespace gc::shell::android

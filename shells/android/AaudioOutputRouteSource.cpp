#include "AaudioOutputRouteSource.h"

#include <juce_core/juce_core.h>

#include "AudioPort.h"
#include "base/String.h"

namespace gc::shell::android
{
using gc::core::io::OutputRoute;
using gc::core::io::OutputRouteChange;

AaudioOutputRouteSource::AaudioOutputRouteSource (const AaudioAudioPort& portIn)
    : port (portIn)
{
}

OutputRouteChange AaudioOutputRouteSource::pollOutputRoute()
{
    OutputRouteChange change;

    JNIEnv* env = juce::getEnv();
    if (env == nullptr)
    {
        change.reason = "output route: unknown (no JNI environment on this thread)";
    }
    else
    {
        jclass cls = env->FindClass ("uk/steveveitch/gridcontroller/MainActivity");
        if (cls == nullptr)
        {
            env->ExceptionClear();
            change.reason = "output route: unknown (MainActivity class not found)";
        }
        else
        {
            const jint deviceId = (jint) port.currentDeviceId();
            jmethodID classify = env->GetStaticMethodID (cls, "classifyOutputRoute", "(I)I");
            jmethodID describe = env->GetStaticMethodID (cls, "describeOutputRoute", "(I)Ljava/lang/String;");
            if (classify == nullptr)
            {
                env->ExceptionClear();
                change.reason = "output route: unknown (classifyOutputRoute not found)";
            }
            else
            {
                const jint kind = env->CallStaticIntMethod (cls, classify, deviceId);
                if (env->ExceptionCheck())
                {
                    env->ExceptionClear();
                    change.reason = "output route: unknown (classification threw)";
                }
                else
                {
                    change.route = kind == 2 ? OutputRoute::bluetooth
                                   : kind == 1 ? OutputRoute::wired
                                               : OutputRoute::unknown;
                    if (describe != nullptr)
                    {
                        auto name = (jstring) env->CallStaticObjectMethod (cls, describe, deviceId);
                        if (env->ExceptionCheck())
                        {
                            env->ExceptionClear();
                        }
                        else if (name != nullptr)
                        {
                            const char* utf8 = env->GetStringUTFChars (name, nullptr);
                            if (utf8 != nullptr)
                            {
                                change.deviceName = gc::String::fromUTF8 (utf8);
                                env->ReleaseStringUTFChars (name, utf8);
                            }
                            env->DeleteLocalRef (name);
                        }
                    }
                    change.reason = gc::String ("output route: ")
                                        + (change.route == OutputRoute::bluetooth ? "bluetooth (playback only)"
                                                                                  : change.route == OutputRoute::wired
                                                                                        ? "wired/other"
                                                                                        : "unknown")
                                        + " - \"" + change.deviceName + "\" (device id "
                                        + gc::String ((int) deviceId) + ")";
                }
            }
            env->DeleteLocalRef (cls);
        }
    }

    const gc::String key = gc::String ((int) change.route) + "|" + change.deviceName;
    change.changed = firstPoll_ ? true : key != lastRouteKey_;
    firstPoll_ = false;
    lastRouteKey_ = key;
    return change;
}
} // namespace gc::shell::android

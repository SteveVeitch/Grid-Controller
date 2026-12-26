#include "PlatformServices.h"

#include <android/log.h>
#include <mutex>
#include "base/String.h"

namespace gc::shell::android
{
using gc::core::io::LogSeverity;

namespace
{
std::mutex g_appDataMutex;
gc::String g_appDataDirectory;
bool g_appDataCached = false;
} // namespace

void AndroidPlatformServices::log (LogSeverity severity, const gc::String& message)
{
    const android_LogPriority priority = severity == LogSeverity::error   ? ANDROID_LOG_ERROR
                                       : severity == LogSeverity::warning ? ANDROID_LOG_WARN
                                                                          : ANDROID_LOG_INFO;
    __android_log_print (priority, "GridController", "%s", message.toRawUTF8());
}

gc::String AndroidPlatformServices::appDataDirectory() const
{
    std::lock_guard<std::mutex> lock (g_appDataMutex);
    if (! g_appDataCached)
    {
        __android_log_print (ANDROID_LOG_ERROR, "GridController",
                             "app data directory requested before the shell cached it (returning empty)");
        return {};
    }
    return g_appDataDirectory;
}

void cacheAppDataDirectory (JNIEnv* env, jobject applicationContext) noexcept
{
    if (env == nullptr || applicationContext == nullptr)
        return;

    gc::String directory;

    jclass contextClass = env->GetObjectClass (applicationContext);
    if (contextClass != nullptr && ! env->ExceptionCheck())
    {
        jmethodID getAppInfo = env->GetMethodID (contextClass, "getApplicationInfo",
                                                 "()Landroid/content/pm/ApplicationInfo;");
        if (getAppInfo != nullptr && ! env->ExceptionCheck())
        {
            jobject appInfo = env->CallObjectMethod (applicationContext, getAppInfo);
            if (! env->ExceptionCheck() && appInfo != nullptr)
            {
                jclass infoClass = env->GetObjectClass (appInfo);
                if (infoClass != nullptr && ! env->ExceptionCheck())
                {
                    jfieldID dataDirField = env->GetFieldID (infoClass, "dataDir", "Ljava/lang/String;");
                    if (dataDirField != nullptr && ! env->ExceptionCheck())
                    {
                        auto* dataDir = static_cast<jstring> (env->GetObjectField (appInfo, dataDirField));
                        if (! env->ExceptionCheck() && dataDir != nullptr)
                        {
                            const char* chars = env->GetStringUTFChars (dataDir, nullptr);
                            if (chars != nullptr)
                            {
                                directory = gc::String (chars);
                                env->ReleaseStringUTFChars (dataDir, chars);
                            }
                            else
                            {
                                env->ExceptionClear();
                            }
                            env->DeleteLocalRef (dataDir);
                        }
                    }
                    else
                    {
                        env->ExceptionClear();
                    }
                    env->DeleteLocalRef (infoClass);
                }
                else
                {
                    env->ExceptionClear();
                }
                env->DeleteLocalRef (appInfo);
            }
            else
            {
                env->ExceptionClear();
            }
        }
        else
        {
            env->ExceptionClear();
        }
        env->DeleteLocalRef (contextClass);
    }
    else
    {
        env->ExceptionClear();
    }

    std::lock_guard<std::mutex> lock (g_appDataMutex);
    g_appDataDirectory = directory;
    g_appDataCached = true;
}
} // namespace gc::shell::android

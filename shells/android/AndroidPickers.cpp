// Story 49 (Epic 3 P4, D49-e): the Android SAF picker implementation (see
// header). The four Java-side chooser statics are the ones the shell used
// before; only the call site moved from the session into this shared
// interface.

#include "AndroidPickers.h"

#include "AndroidHost.h"

#include <jni.h>

namespace gc::shell::android
{
namespace
{
constexpr const char* kActivityClass = "uk/steveveitch/gridcontroller/MainActivity";

// Resolves the cached MainActivity class (local ref); empty on failure. The
// caller must DeleteLocalRef it (wrap in a local Ref below).
struct LocalClass final
{
    JNIEnv* env = nullptr;
    jclass cls = nullptr;

    LocalClass (JNIEnv* envIn, const char* name) : env (envIn)
    {
        if (env == nullptr)
            return;
        cls = env->FindClass (name);
        if (cls == nullptr || env->ExceptionCheck())
        {
            env->ExceptionClear();
            cls = nullptr;
        }
    }
    ~LocalClass()
    {
        if (env != nullptr && cls != nullptr)
            env->DeleteLocalRef (cls);
    }
    LocalClass (const LocalClass&) = delete;
    LocalClass& operator= (const LocalClass&) = delete;
};

struct LocalString final
{
    JNIEnv* env = nullptr;
    jstring ref = nullptr;

    LocalString (JNIEnv* envIn, const gc::String& text) : env (envIn)
    {
        if (env == nullptr)
            return;
        ref = env->NewStringUTF (text.toRawUTF8());
        if (ref == nullptr || env->ExceptionCheck())
        {
            env->ExceptionClear();
            ref = nullptr;
        }
    }
    ~LocalString()
    {
        if (env != nullptr && ref != nullptr)
            env->DeleteLocalRef (ref);
    }
    LocalString (const LocalString&) = delete;
    LocalString& operator= (const LocalString&) = delete;
};

void callStaticVoid (const char* methodName, const char* signature,
                     const gc::String* textArgument, bool boolArgument, bool hasBool)
{
    ScopedEnv scoped;
    JNIEnv* env = scoped.get();
    if (env == nullptr)
        return;
    LocalClass activity (env, kActivityClass);
    if (activity.cls == nullptr)
        return;
    jmethodID method = env->GetStaticMethodID (activity.cls, methodName, signature);
    if (method == nullptr || env->ExceptionCheck())
    {
        env->ExceptionClear();
        return;
    }
    if (textArgument != nullptr)
    {
        LocalString text (env, *textArgument);
        if (text.ref == nullptr)
            return;
        env->CallStaticVoidMethod (activity.cls, method, text.ref);
    }
    else if (hasBool)
    {
        env->CallStaticVoidMethod (activity.cls, method,
                                   static_cast<jboolean> (boolArgument ? JNI_TRUE : JNI_FALSE));
    }
    else
    {
        env->CallStaticVoidMethod (activity.cls, method);
    }
    if (env->ExceptionCheck())
        env->ExceptionClear();
}
} // namespace

void AndroidPickers::pickImportPaths (PathsDone done)
{
    if (pendingImport_ != nullptr)
    {
        PathsDone previous = std::move (pendingImport_);
        pendingImport_ = nullptr;
        previous (gc::StringArray());
    }
    pendingImport_ = std::move (done);
    callStaticVoid ("launchSafPicker", "(Z)V", nullptr, false, true);
}

void AndroidPickers::pickStemsFolder (PathDone done)
{
    if (pendingStems_ != nullptr)
    {
        PathDone previous = std::move (pendingStems_);
        pendingStems_ = nullptr;
        previous (gc::String());
    }
    pendingMix_ = nullptr;
    pendingStems_ = std::move (done);
    callStaticVoid ("launchSafExportTree", "()V", nullptr, false, false);
}

void AndroidPickers::pickMixExportPath (PathDone done)
{
    if (pendingMix_ != nullptr)
    {
        PathDone previous = std::move (pendingMix_);
        pendingMix_ = nullptr;
        previous (gc::String());
    }
    pendingStems_ = nullptr;
    pendingMix_ = std::move (done);
    const gc::String suggested (gc::ui::PlatformPickers::mixExportFileName());
    callStaticVoid ("launchSafCreateDocument", "(Ljava/lang/String;)V", &suggested, false, false);
}

void AndroidPickers::pickPatternExportPath (const gc::String& suggestedFileName, PathDone done)
{
    if (pendingPatternSave_ != nullptr)
    {
        PathDone previous = std::move (pendingPatternSave_);
        pendingPatternSave_ = nullptr;
        previous (gc::String());
    }
    pendingPatternSave_ = std::move (done);
    callStaticVoid ("launchSafCreatePatternDocument", "(Ljava/lang/String;)V",
                    &suggestedFileName, false, false);
}

void AndroidPickers::pickPatternImportPath (PathDone done)
{
    if (pendingPatternLoad_ != nullptr)
    {
        PathDone previous = std::move (pendingPatternLoad_);
        pendingPatternLoad_ = nullptr;
        previous (gc::String());
    }
    pendingPatternLoad_ = std::move (done);
    callStaticVoid ("launchSafOpenPatternDocument", "()V", nullptr, false, false);
}

void AndroidPickers::onSafPicked (bool tree, const gc::StringArray& uris)
{
    (void) tree;
    PathsDone done = std::move (pendingImport_);
    pendingImport_ = nullptr;
    if (done != nullptr)
        done (uris);
}

void AndroidPickers::onSafExportPicked (bool tree, const gc::String& uri)
{
    PathDone done;
    if (tree)
    {
        done = std::move (pendingStems_);
        pendingStems_ = nullptr;
    }
    else
    {
        done = std::move (pendingMix_);
        pendingMix_ = nullptr;
    }
    if (done != nullptr)
        done (uri);
}

void AndroidPickers::onSafPatternPicked (bool create, const gc::String& uri)
{
    PathDone done;
    if (create)
    {
        done = std::move (pendingPatternSave_);
        pendingPatternSave_ = nullptr;
    }
    else
    {
        done = std::move (pendingPatternLoad_);
        pendingPatternLoad_ = nullptr;
    }
    if (done != nullptr)
        done (uri);
}
} // namespace gc::shell::android

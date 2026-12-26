// Story 49 (Epic 3 P4, D49-a/d): the Android production host. Owns the
// gc::Root over the shared component tree and the presentation into a
// SurfaceView's ANativeWindow; input, IME text, keys, magnification, frame and
// poll arrive from GcSurfaceView's JNI bridges. Converted from the story-41
// host-spike card host (the spike's card and bench paths are retired).
//
// Lifecycle: the Activity's onCreate bridge creates the first view; a later
// onCreate (activity recreation) re-attaches the new view to the same Root
// (AD-2: the engine and session survive configuration changes).
#pragma once

#include "ui/fw/Component.h"
#include "ui/fw/Root.h"

#include <android/native_window.h>
#include <jni.h>

#include <functional>
#include <memory>

namespace gc::shell::android
{
// The cached JavaVM (JNI_OnLoad), and the per-thread environment lookup.
void setJavaVm (JavaVM* vm) noexcept;
[[nodiscard]] JNIEnv* shellEnv() noexcept;

// Attaches the calling thread for its lifetime when needed (the import thread
// and other non-UI callers of the JNI bridges).
class ScopedEnv final
{
public:
    ScopedEnv() noexcept;
    ~ScopedEnv();
    ScopedEnv (const ScopedEnv&) = delete;
    ScopedEnv& operator= (const ScopedEnv&) = delete;

    [[nodiscard]] JNIEnv* get() const noexcept { return env; }

private:
    JavaVM* vm = nullptr;
    JNIEnv* env = nullptr;
    bool attached = false;
};

class AndroidHost final : private gc::Root::Backend
{
public:
    struct Options
    {
        std::function<void (const char*)> logSink;
    };

    AndroidHost (std::unique_ptr<gc::Component> rootComponent, JNIEnv* env, jobject view,
                 Options options = {});
    ~AndroidHost() override;
    GC_DECLARE_NON_COPYABLE (AndroidHost)

    [[nodiscard]] gc::Root& root() noexcept { return *rootPtr; }
    [[nodiscard]] gc::Component& component() noexcept { return *componentOwner; }

    // Activity lifecycle: a recreated Activity supplies a fresh view; the same
    // Root and component tree carry on. detachView releases the native window.
    void attachView (JNIEnv* env, jobject view) noexcept;
    void detachView() noexcept;

    void surfaceEvent (JNIEnv* env, int what, jobject surface, int widthPx, int heightPx, float density);
    void touch (int pointerId, int action, float physicalX, float physicalY, long long dispatchLagMs);
    void frame();
    void poll();
    void text (JNIEnv* env, jstring value);
    void key (int code);
    void magnify (float physicalX, float physicalY, float scaleFactor);
    void displayChanged (int displayId, int widthPx, int heightPx, float density);

private:
    // gc::Root::Backend
    void present (const gc::PixelBuffer& buffer) override;
    void requestFrame() override;
    void post (std::function<void()> fn) override;
    void startTextInput() override;
    void stopTextInput() override;
    bool systemFont (bool monospace, bool bold,
                     std::vector<std::uint8_t>& bytes,
                     std::string& descriptor, int& faceIndex) override;

    void releaseView() noexcept;
    void attachWindow (JNIEnv* env, jobject surface);
    void releaseWindow();
    void applySurfaceSize (int width, int height, float density);

    std::unique_ptr<gc::Component> componentOwner;
    std::unique_ptr<gc::Root> rootPtr;
    std::function<void (const char*)> logSink;

    jobject viewRef = nullptr;
    jmethodID midRequestFrame = nullptr;
    jmethodID midPostPoll = nullptr;
    jmethodID midSetKeyboard = nullptr;

    ANativeWindow* window = nullptr;
    int surfaceW = 0;
    int surfaceH = 0;
    float currentDensity = 1.0f;
    bool startupLogged = false;
    bool windowFormatLogged = false;
};
} // namespace gc::shell::android

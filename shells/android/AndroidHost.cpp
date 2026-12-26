// Story 49 (Epic 3 P4, D49-d): the Android production host (see header).
// Converted in place from the story-41 host-spike card host: the same
// ANativeWindow presentation copy (with the RGBA_8888 red/blue swizzle),
// AFontMatcher system-font loading with the candidate-file fallback, and the
// JNI view bridges, now driving the shared gc::Root over any gc::Component
// root (the Android shell passes the shared MainView).

#include "AndroidHost.h"

#include <android/font.h>
#include <android/font_matcher.h>
#include <android/log.h>
#include <android/native_window_jni.h>
#include <android/rect.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

namespace gc::shell::android
{
namespace
{
constexpr const char* kTag = "GridController";

JavaVM* g_vm = nullptr;

std::int64_t wallMsNow()
{
    return std::chrono::duration_cast<std::chrono::milliseconds> (
               std::chrono::system_clock::now().time_since_epoch())
        .count();
}

void logLine (const char* line)
{
    if (line != nullptr)
        __android_log_print (ANDROID_LOG_INFO, kTag, "%s", line);
}

void logf (const char* fmt, ...)
{
    if (fmt == nullptr)
        return;

    char buffer[1024];
    std::va_list args;
    va_start (args, fmt);
    const int written = std::vsnprintf (buffer, sizeof (buffer), fmt, args);
    va_end (args);
    if (written <= 0)
        return;
    buffer[sizeof (buffer) - 1] = '\0';
    logLine (buffer);
}

bool readFile (const std::string& path, std::vector<std::uint8_t>& bytes)
{
    std::ifstream file (path, std::ios::binary);
    if (! file.is_open())
        return false;

    file.seekg (0, std::ios::end);
    const std::streamoff endPos = file.tellg();
    if (endPos <= 0)
        return false;
    file.seekg (0, std::ios::beg);

    bytes.resize (static_cast<std::size_t> (endPos));
    file.read (reinterpret_cast<char*> (bytes.data()), static_cast<std::streamsize> (bytes.size()));
    if (! file)
    {
        bytes.clear();
        return false;
    }
    return true;
}

std::uint32_t swapRedBlue (std::uint32_t argb)
{
    return (argb & 0xFF00FF00u) | ((argb & 0x00FF0000u) >> 16) | ((argb & 0x000000FFu) << 16);
}

std::function<void (const char*)> makeLogSink()
{
    return [] (const char* line) { logLine (line); };
}
} // namespace

void setJavaVm (JavaVM* vm) noexcept
{
    g_vm = vm;
}

JNIEnv* shellEnv() noexcept
{
    if (g_vm == nullptr)
        return nullptr;

    JNIEnv* env = nullptr;
    if (g_vm->GetEnv (reinterpret_cast<void**> (&env), JNI_VERSION_1_6) != JNI_OK)
        return nullptr;
    return env;
}

ScopedEnv::ScopedEnv() noexcept
{
    vm = g_vm;
    if (vm == nullptr)
        return;

    if (vm->GetEnv (reinterpret_cast<void**> (&env), JNI_VERSION_1_6) == JNI_OK)
        return;

    env = nullptr;
    if (vm->AttachCurrentThread (&env, nullptr) == JNI_OK)
        attached = true;
}

ScopedEnv::~ScopedEnv()
{
    if (attached && vm != nullptr)
        vm->DetachCurrentThread();
}

AndroidHost::AndroidHost (std::unique_ptr<gc::Component> rootComponent, JNIEnv* env, jobject view,
                          Options options)
    : componentOwner (std::move (rootComponent)),
      logSink (std::move (options.logSink))
{
    if (! logSink)
        logSink = makeLogSink();

    gc::Root::Options rootOptions;
    rootOptions.logSink = logSink;
    rootPtr = std::make_unique<gc::Root> (static_cast<gc::Root::Backend&> (*this), *componentOwner,
                                          rootOptions);

    attachView (env, view);
    (void) env;
}

AndroidHost::~AndroidHost()
{
    releaseView();
    releaseWindow();
}

void AndroidHost::attachView (JNIEnv* env, jobject view) noexcept
{
    releaseView();

    if (env == nullptr || view == nullptr)
        return;

    viewRef = env->NewGlobalRef (view);
    if (viewRef == nullptr)
        return;

    jclass cls = env->GetObjectClass (view);
    if (cls == nullptr)
    {
        env->ExceptionClear();
        releaseView();
        return;
    }
    midRequestFrame = env->GetMethodID (cls, "requestFrame", "()V");
    midPostPoll = env->GetMethodID (cls, "postPoll", "()V");
    midSetKeyboard = env->GetMethodID (cls, "setKeyboardWanted", "(Z)V");
    if (env->ExceptionCheck())
        env->ExceptionClear();
    env->DeleteLocalRef (cls);

    // A new view means the old native window is gone; surfaceCreated follows.
    if (rootPtr != nullptr && midPostPoll != nullptr)
    {
        env->CallVoidMethod (viewRef, midPostPoll);
        if (env->ExceptionCheck())
            env->ExceptionClear();
    }
}

void AndroidHost::releaseView() noexcept
{
    if (viewRef == nullptr)
        return;

    if (JNIEnv* env = shellEnv())
    {
        env->DeleteGlobalRef (viewRef);
    }
    viewRef = nullptr;
    midRequestFrame = nullptr;
    midPostPoll = nullptr;
    midSetKeyboard = nullptr;
}

void AndroidHost::detachView() noexcept
{
    releaseWindow();
    surfaceW = 0;
    surfaceH = 0;
    releaseView();
}

// gc::Root::Backend
void AndroidHost::present (const gc::PixelBuffer& buffer)
{
    if (window == nullptr || buffer.pixels == nullptr || buffer.width <= 0 || buffer.height <= 0
        || buffer.dirtyW <= 0 || buffer.dirtyH <= 0)
        return;

    ANativeWindow_Buffer out {};
    ARect dirtyRect { buffer.dirtyX, buffer.dirtyY,
                      buffer.dirtyX + buffer.dirtyW, buffer.dirtyY + buffer.dirtyH };
    const int32_t lockResult = ANativeWindow_lock (window, &out, &dirtyRect);
    if (lockResult != 0)
    {
        logf ("android: present lock failed code=%d", static_cast<int> (lockResult));
        return;
    }

    auto* destinationBase = static_cast<std::uint32_t*> (out.bits);
    if (destinationBase != nullptr)
    {
        const bool swap = out.format == WINDOW_FORMAT_RGBA_8888;
        if (! windowFormatLogged)
        {
            windowFormatLogged = true;
            logf ("android: surface buffer format=%d stride=%d swapRB=%d",
                  static_cast<int> (out.format), static_cast<int> (out.stride), swap ? 1 : 0);
        }

        const int maxX = std::min (buffer.width - buffer.dirtyX, static_cast<int> (out.width) - buffer.dirtyX);
        const int maxY = std::min (buffer.height - buffer.dirtyY, static_cast<int> (out.height) - buffer.dirtyY);
        const int copyW = std::min (buffer.dirtyW, maxX);
        const int copyH = std::min (buffer.dirtyH, maxY);
        for (int row = 0; row < copyH; ++row)
        {
            const std::uint32_t* source = buffer.pixels
                                        + static_cast<std::size_t> (buffer.dirtyY + row) * static_cast<std::size_t> (buffer.width)
                                        + static_cast<std::size_t> (buffer.dirtyX);
            std::uint32_t* destination = destinationBase
                                       + static_cast<std::size_t> (buffer.dirtyY + row) * static_cast<std::size_t> (out.stride)
                                       + static_cast<std::size_t> (buffer.dirtyX);
            if (swap)
            {
                for (int col = 0; col < copyW; ++col)
                    destination[col] = swapRedBlue (source[col]);
            }
            else
            {
                std::memcpy (destination, source, static_cast<std::size_t> (copyW) * sizeof (std::uint32_t));
            }
        }
    }

    ANativeWindow_unlockAndPost (window);
}

void AndroidHost::requestFrame()
{
    if (midRequestFrame == nullptr || viewRef == nullptr)
        return;

    JNIEnv* env = shellEnv();
    if (env == nullptr)
        return;
    env->CallVoidMethod (viewRef, midRequestFrame);
    if (env->ExceptionCheck())
        env->ExceptionClear();
}

void AndroidHost::post (std::function<void()> fn)
{
    (void) fn;
    if (midPostPoll == nullptr || viewRef == nullptr)
        return;

    // May run on the import thread: attach for the call.
    ScopedEnv scoped;
    JNIEnv* env = scoped.get();
    if (env == nullptr)
        return;
    env->CallVoidMethod (viewRef, midPostPoll);
    if (env->ExceptionCheck())
        env->ExceptionClear();
}

void AndroidHost::startTextInput()
{
    if (midSetKeyboard == nullptr || viewRef == nullptr)
        return;

    JNIEnv* env = shellEnv();
    if (env == nullptr)
        return;
    env->CallVoidMethod (viewRef, midSetKeyboard, static_cast<jboolean> (JNI_TRUE));
    if (env->ExceptionCheck())
        env->ExceptionClear();
}

void AndroidHost::stopTextInput()
{
    if (midSetKeyboard == nullptr || viewRef == nullptr)
        return;

    JNIEnv* env = shellEnv();
    if (env == nullptr)
        return;
    env->CallVoidMethod (viewRef, midSetKeyboard, static_cast<jboolean> (JNI_FALSE));
    if (env->ExceptionCheck())
        env->ExceptionClear();
}

bool AndroidHost::systemFont (bool monospace, bool bold,
                              std::vector<std::uint8_t>& bytes,
                              std::string& descriptor, int& faceIndex)
{
    bytes.clear();
    descriptor.clear();
    faceIndex = 0;

    const char* label = monospace ? "mono" : (bold ? "sans-bold" : "sans");
    const char* family = monospace ? "monospace" : "sans-serif";

    std::string path;
    int collectionIndex = 0;
    bool ok = false;

    AFontMatcher* matcher = AFontMatcher_create();
    if (matcher != nullptr)
    {
        AFontMatcher_setStyle (matcher,
                               bold ? static_cast<uint16_t> (AFONT_WEIGHT_BOLD)
                                    : static_cast<uint16_t> (AFONT_WEIGHT_NORMAL),
                               false);
        const uint16_t sample[] = { 't', 'e', 's', 't' };
        AFont* font = AFontMatcher_match (matcher, family, sample, 4, nullptr);
        if (font != nullptr)
        {
            const char* file = AFont_getFontFilePath (font);
            if (file != nullptr && *file != '\0')
            {
                path = file;
                collectionIndex = static_cast<int> (AFont_getCollectionIndex (font));
                ok = readFile (path, bytes);
            }
            AFont_close (font);
        }
        AFontMatcher_destroy (matcher);
    }

    if (! ok)
    {
        const char* candidates[5] = { nullptr, nullptr, nullptr, nullptr, nullptr };
        int candidateCount = 0;
        if (monospace)
        {
            candidates[candidateCount++] = "/system/fonts/DroidSansMono.ttf";
            candidates[candidateCount++] = "/system/fonts/RobotoMono-Regular.ttf";
            candidates[candidateCount++] = "/system/fonts/CutiveMono.ttf";
        }
        else if (bold)
        {
            candidates[candidateCount++] = "/system/fonts/Roboto-Bold.ttf";
            candidates[candidateCount++] = "/system/fonts/RobotoStatic-Bold.ttf";
            candidates[candidateCount++] = "/system/fonts/RobotoStatic-Regular.ttf";
            candidates[candidateCount++] = "/system/fonts/Roboto-Regular.ttf";
        }
        else
        {
            candidates[candidateCount++] = "/system/fonts/Roboto-Regular.ttf";
            candidates[candidateCount++] = "/system/fonts/RobotoStatic-Regular.ttf";
            candidates[candidateCount++] = "/system/fonts/DroidSans.ttf";
        }

        for (int index = 0; index < candidateCount && ! ok; ++index)
        {
            path = candidates[index];
            collectionIndex = 0;
            ok = readFile (path, bytes);
        }
    }

    if (! ok)
    {
        logf ("android: font face=%s resolve=failed", label);
        return false;
    }

    descriptor = path;
    faceIndex = collectionIndex;
    logf ("android: font face=%s source=%s bytes=%d faceIndex=%d",
          label, descriptor.c_str(), static_cast<int> (bytes.size()), faceIndex);
    return true;
}

void AndroidHost::surfaceEvent (JNIEnv* env, int what, jobject surface, int width, int height, float density)
{
    if (density > 0.01f)
        currentDensity = density;

    if (what == 0)
    {
        logf ("android: surface created w=%d h=%d", width, height);
        if (surface != nullptr)
            attachWindow (env, surface);
        if (width > 0 && height > 0)
            applySurfaceSize (width, height, density);
    }
    else if (what == 1)
    {
        logf ("android: surface changed w=%d h=%d", width, height);
        if (surface != nullptr)
            attachWindow (env, surface);
        applySurfaceSize (width, height, density);
    }
    else
    {
        logf ("android: surface destroyed");
        releaseWindow();
        surfaceW = 0;
        surfaceH = 0;
    }
}

void AndroidHost::touch (int pointerId, int action, float physicalX, float physicalY, long long dispatchLagMs)
{
    const float x = physicalX / currentDensity;
    const float y = physicalY / currentDensity;
    const std::int64_t wall = wallMsNow();
    if (action != 1)
    {
        const char* op = action == 0 ? "down" : "up";
        logf ("android: dispatch op=%s pointer=%d dispatchLagMs=%lld", op, pointerId, dispatchLagMs);
    }

    if (action == 0)
        rootPtr->onPointerDown (pointerId, x, y, wall);
    else if (action == 1)
        rootPtr->onPointerMove (pointerId, x, y, wall);
    else
        rootPtr->onPointerUp (pointerId, x, y, wall);
}

void AndroidHost::frame()
{
    rootPtr->onFrame();
}

void AndroidHost::poll()
{
    rootPtr->onPoll();
}

void AndroidHost::text (JNIEnv* env, jstring value)
{
    if (env == nullptr || value == nullptr)
        return;

    const char* chars = env->GetStringUTFChars (value, nullptr);
    if (chars == nullptr)
    {
        env->ExceptionClear();
        return;
    }

    std::string utf8 (chars);
    env->ReleaseStringUTFChars (value, chars);
    if (! utf8.empty())
        rootPtr->onTextInput (utf8.c_str());
}

void AndroidHost::key (int code)
{
    gc::Key mapped = gc::Key::tab;
    switch (code)
    {
        case 0: mapped = gc::Key::backspace; break;
        case 1: mapped = gc::Key::del; break;
        case 2: mapped = gc::Key::left; break;
        case 3: mapped = gc::Key::right; break;
        case 4: mapped = gc::Key::home; break;
        case 5: mapped = gc::Key::end; break;
        case 6: mapped = gc::Key::enter; break;
        case 7: mapped = gc::Key::escape; break;
        case 8: mapped = gc::Key::tab; break;
        default: break;
    }
    rootPtr->onKey (mapped);
}

void AndroidHost::magnify (float physicalX, float physicalY, float scaleFactor)
{
    rootPtr->onMagnify (physicalX / currentDensity, physicalY / currentDensity, scaleFactor, wallMsNow());
}

void AndroidHost::displayChanged (int displayId, int widthPx, int heightPx, float density)
{
    logf ("android: display change displayId=%d w=%d h=%d density=%.3f",
          displayId, widthPx, heightPx, density);
    if (density > 0.01f && std::fabs (density - currentDensity) > 0.0001f)
    {
        currentDensity = density;
        rootPtr->onScaleFactorChanged (currentDensity);
    }
}

void AndroidHost::attachWindow (JNIEnv* env, jobject surface)
{
    releaseWindow();
    if (env != nullptr && surface != nullptr)
        window = ANativeWindow_fromSurface (env, surface);
}

void AndroidHost::releaseWindow()
{
    if (window != nullptr)
    {
        ANativeWindow_release (window);
        window = nullptr;
    }
}

void AndroidHost::applySurfaceSize (int width, int height, float density)
{
    if (width <= 0 || height <= 0)
        return;

    surfaceW = width;
    surfaceH = height;
    if (density > 0.01f)
        currentDensity = density;

    if (window != nullptr)
    {
        const int32_t result = ANativeWindow_setBuffersGeometry (window, width, height,
                                                                 WINDOW_FORMAT_RGBA_8888);
        if (result != 0)
            logf ("android: surface geometry failed code=%d", static_cast<int> (result));
    }

    rootPtr->onScaleFactorChanged (currentDensity);
    rootPtr->onResize (width, height);

    if (! startupLogged)
    {
        startupLogged = true;
        logf ("android: build=%s platform=android root=%dx%d scale=%.3f",
              #ifdef NDEBUG
              "release",
              #else
              "debug",
              #endif
              width, height, currentDensity);
    }

    logf ("android: resize w=%d h=%d scale=%.3f reason=surface_changed",
          rootPtr->logicalWidth(), rootPtr->logicalHeight(), currentDensity);
}
} // namespace gc::shell::android

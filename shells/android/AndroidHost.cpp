// Story 41 (Epic 3 P1): Android SurfaceView host presenting the throwaway
// host-spike card through ui/fw/Root. Compiled only with GC_HOST_SPIKE=1;
// the default Android build does not link or run any of this.

#include "AndroidHost.h"

#include <android/font.h>
#include <android/font_matcher.h>
#include <android/log.h>
#include <android/native_window.h>
#include <android/native_window_jni.h>
#include <android/rect.h>
#include <jni.h>

#include "ui/fw/SpikeRoot.h"
#include "ui/fw/SpikeCard.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <functional>
#include <string>
#include <vector>

namespace gc::shell::android
{
namespace
{
constexpr const char* kTag = "GridController";
constexpr int kCompactThreshold = 1160;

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
    const std::streamoff size = file.tellg();
    if (size <= 0)
        return false;
    file.seekg (0, std::ios::beg);

    bytes.resize (static_cast<std::size_t> (size));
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

std::string g_pendingBenchMode;
int g_pendingBenchFrames = 240;
int g_pendingSafeBottomPx = 0;
float g_pendingSafeDensity = 1.0f;

class AndroidHost final : public gc::SpikeRoot::Backend
{
public:
    AndroidHost (JNIEnv* env, jobject view)
        : card (makeLogSink()),
          root (*this, card, makeLogSink())
    {
        card.attachRoot (root);
        benchMode = g_pendingBenchMode;
        benchFrames = std::max (1, g_pendingBenchFrames);
        if (g_pendingSafeDensity > 0.01f)
            root.setSafeAreaBottom (static_cast<float> (g_pendingSafeBottomPx) / g_pendingSafeDensity);

        if (env != nullptr)
        {
            env->GetJavaVM (&vm);
            if (view != nullptr)
            {
                viewRef = env->NewGlobalRef (view);
                jclass cls = env->GetObjectClass (view);
                if (cls != nullptr)
                {
                    midRequestFrame = env->GetMethodID (cls, "requestFrame", "()V");
                    midPostPoll = env->GetMethodID (cls, "postPoll", "()V");
                    midSetKeyboard = env->GetMethodID (cls, "setKeyboardWanted", "(Z)V");
                }
            }
        }
    }

    ~AndroidHost() override
    {
        releaseWindow();
        if (vm != nullptr && viewRef != nullptr)
        {
            if (JNIEnv* env = getEnv())
                env->DeleteGlobalRef (viewRef);
        }
        viewRef = nullptr;
    }

    // gc::SpikeRoot::Backend
    void present (const gc::PixelBuffer& buffer) override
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
            logf ("host-spike: present lock failed code=%d", static_cast<int> (lockResult));
            return;
        }

        auto* destinationBase = static_cast<std::uint32_t*> (out.bits);
        if (destinationBase != nullptr)
        {
            const bool swap = out.format == WINDOW_FORMAT_RGBA_8888;
            if (! windowFormatLogged)
            {
                windowFormatLogged = true;
                logf ("host-spike: surface buffer format=%d stride=%d swapRB=%d",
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

    void requestFrame() override
    {
        callVoidMethod (midRequestFrame);
    }

    void post (std::function<void()> fn) override
    {
        (void) fn;
        callVoidMethod (midPostPoll);
    }

    void startTextInput() override
    {
        callVoidMethod (midSetKeyboard, static_cast<jboolean> (JNI_TRUE));
    }

    void stopTextInput() override
    {
        callVoidMethod (midSetKeyboard, static_cast<jboolean> (JNI_FALSE));
    }

    bool systemFont (bool monospace, bool bold,
                     std::vector<std::uint8_t>& bytes,
                     std::string& descriptor, int& faceIndex) override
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
            logf ("host-spike: font face=%s resolve=failed", label);
            return false;
        }

        descriptor = path;
        faceIndex = collectionIndex;
        logf ("host-spike: font face=%s source=%s bytes=%d faceIndex=%d",
              label, descriptor.c_str(), static_cast<int> (bytes.size()), faceIndex);
        return true;
    }

    void configure (const std::string& mode, int frames)
    {
        benchMode = mode;
        benchFrames = std::max (1, frames);
        maybeStartBench();
    }

    void surfaceEvent (JNIEnv* env, int what, jobject surface, int width, int height, float density)
    {
        if (density > 0.01f)
            currentDensity = density;

        if (what == 0)
        {
            logf ("host-spike: surface created w=%d h=%d", width, height);
            if (surface != nullptr)
                attachWindow (env, surface);
            if (width > 0 && height > 0)
                applySurfaceSize (width, height, density);
        }
        else if (what == 1)
        {
            logf ("host-spike: surface changed w=%d h=%d", width, height);
            if (surface != nullptr)
                attachWindow (env, surface);
            applySurfaceSize (width, height, density);
        }
        else
        {
            logf ("host-spike: surface destroyed");
            releaseWindow();
            surfaceW = 0;
            surfaceH = 0;
        }
    }

    void touch (int pointerId, int action, float physicalX, float physicalY, long long dispatchLagMs)
    {
        const float x = physicalX / currentDensity;
        const float y = physicalY / currentDensity;
        const std::int64_t wall = wallMsNow();
        const char* op = action == 0 ? "down" : (action == 1 ? "move" : "up");
        if (action != 1)
            logf ("host-spike: dispatch op=%s pointer=%d dispatchLagMs=%lld", op, pointerId, dispatchLagMs);

        if (action == 0)
            root.onPointerDown (pointerId, x, y, wall);
        else if (action == 1)
            root.onPointerMove (pointerId, x, y, wall);
        else
            root.onPointerUp (pointerId, x, y, wall);
    }

    void frame()
    {
        root.onFrame();
    }

    void poll()
    {
        root.onPoll();
    }

    void text (JNIEnv* env, jstring value)
    {
        if (env == nullptr || value == nullptr)
            return;

        const char* chars = env->GetStringUTFChars (value, nullptr);
        if (chars == nullptr)
            return;

        std::string utf8 (chars);
        env->ReleaseStringUTFChars (value, chars);
        if (! utf8.empty())
            root.onTextInput (utf8.c_str());
    }

    void key (int code)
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
        root.onKey (mapped);
    }

    void magnify (float physicalX, float physicalY, float factor)
    {
        root.onMagnify (physicalX / currentDensity, physicalY / currentDensity, factor, wallMsNow());
    }

    void displayChanged (int displayId, int widthPx, int heightPx, float density)
    {
        logf ("host-spike: display change displayId=%d w=%d h=%d density=%.3f",
              displayId, widthPx, heightPx, density);
        if (density > 0.01f && std::fabs (density - currentDensity) > 0.0001f)
        {
            currentDensity = density;
            root.onScaleFactorChanged (currentDensity);
        }
    }

    void safeArea (int bottomPx, float density)
    {
        if (density > 0.01f)
            root.setSafeAreaBottom (static_cast<float> (bottomPx) / density);
    }

private:
    static std::function<void (const char*)> makeLogSink()
    {
        return [] (const char* line) { logLine (line); };
    }

    JNIEnv* getEnv() const
    {
        if (vm == nullptr)
            return nullptr;

        JNIEnv* env = nullptr;
        if (vm->GetEnv (reinterpret_cast<void**> (&env), JNI_VERSION_1_6) != JNI_OK)
            return nullptr;
        return env;
    }

    void callVoidMethod (jmethodID method) const
    {
        callVoidMethod (method, static_cast<jboolean> (JNI_FALSE));
    }

    void callVoidMethod (jmethodID method, jboolean argument) const
    {
        if (method == nullptr || viewRef == nullptr)
            return;

        JNIEnv* env = getEnv();
        if (env == nullptr)
            return;

        if (method == midSetKeyboard)
            env->CallVoidMethod (viewRef, method, argument);
        else
            env->CallVoidMethod (viewRef, method);
    }

    void attachWindow (JNIEnv* env, jobject surface)
    {
        releaseWindow();
        if (env != nullptr && surface != nullptr)
            window = ANativeWindow_fromSurface (env, surface);
    }

    void releaseWindow()
    {
        if (window != nullptr)
        {
            ANativeWindow_release (window);
            window = nullptr;
        }
    }

    void applySurfaceSize (int width, int height, float density)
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
                logf ("host-spike: surface geometry failed code=%d", static_cast<int> (result));
        }

        root.onScaleFactorChanged (currentDensity);
        root.onResize (width, height);
        compactEquivalent = root.logicalWidth() < kCompactThreshold;

        if (! startupLogged)
        {
            startupLogged = true;
            logf ("host-spike: build=%s platform=android root=%dx%d scale=%.3f",
                  #ifdef NDEBUG
                  "release",
                  #else
                  "debug",
                  #endif
                  width, height, currentDensity);
        }

        logf ("host-spike: resize w=%d h=%d scale=%.3f reason=surface_changed compactEquivalent=%d threshold=%d",
              root.logicalWidth(), root.logicalHeight(), currentDensity,
              compactEquivalent ? 1 : 0, kCompactThreshold);

        maybeStartBench();
    }

    void maybeStartBench()
    {
        if (benchStarted || benchMode.empty() || window == nullptr || surfaceW <= 0 || surfaceH <= 0)
            return;

        benchStarted = true;
        root.runBench (benchMode, benchFrames);
    }

    JavaVM* vm = nullptr;
    jobject viewRef = nullptr;
    jmethodID midRequestFrame = nullptr;
    jmethodID midPostPoll = nullptr;
    jmethodID midSetKeyboard = nullptr;

    SpikeCard card;
    gc::SpikeRoot root;

    ANativeWindow* window = nullptr;
    int surfaceW = 0;
    int surfaceH = 0;
    float currentDensity = 1.0f;
    bool compactEquivalent = false;
    bool startupLogged = false;
    bool windowFormatLogged = false;

    std::string benchMode;
    int benchFrames = 240;
    bool benchStarted = false;
};

AndroidHost* g_host = nullptr;

AndroidHost* ensureHost (JNIEnv* env, jobject view)
{
    if (g_host == nullptr)
        g_host = new AndroidHost (env, view);
    return g_host;
}

} // namespace

void spikeConfigure (const char* benchMode, int frames)
{
    g_pendingBenchMode = benchMode != nullptr ? benchMode : "";
    g_pendingBenchFrames = std::max (1, frames);
    if (g_host != nullptr)
        g_host->configure (g_pendingBenchMode, g_pendingBenchFrames);
}

void spikeOnDisplayChanged (int displayId, int widthPx, int heightPx, float density)
{
    if (g_host != nullptr)
        g_host->displayChanged (displayId, widthPx, heightPx, density);
    else
        logf ("host-spike: display change displayId=%d w=%d h=%d density=%.3f",
              displayId, widthPx, heightPx, density);
}

void spikeOnSafeAreaInsets (int bottomPx, float density)
{
    g_pendingSafeBottomPx = bottomPx;
    g_pendingSafeDensity = density > 0.01f ? density : 1.0f;
    if (g_host != nullptr)
        g_host->safeArea (bottomPx, density);
}

void spikeOnMagnify (float focusXPhysical, float focusYPhysical, long long timeMs, float scaleFactor)
{
    (void) timeMs;
    if (g_host != nullptr)
        g_host->magnify (focusXPhysical, focusYPhysical, scaleFactor);
}

extern "C"
{
JNIEXPORT void JNICALL
Java_uk_steveveitch_gridcontroller_GcSurfaceView_nativeConfigure (JNIEnv* env, jclass /*clazz*/,
                                                                  jstring mode, jint frames)
{
    std::string text;
    if (env != nullptr && mode != nullptr)
    {
        const char* chars = env->GetStringUTFChars (mode, nullptr);
        if (chars != nullptr)
        {
            text = chars;
            env->ReleaseStringUTFChars (mode, chars);
        }
    }
    spikeConfigure (text.c_str(), static_cast<int> (frames));
}

JNIEXPORT void JNICALL
Java_uk_steveveitch_gridcontroller_GcSurfaceView_nativeSurface (JNIEnv* env, jobject thiz,
                                                                jint what, jobject surface,
                                                                jint width, jint height, jfloat density)
{
    ensureHost (env, thiz)->surfaceEvent (env, static_cast<int> (what), surface,
                                          static_cast<int> (width), static_cast<int> (height),
                                          static_cast<float> (density));
}

JNIEXPORT void JNICALL
Java_uk_steveveitch_gridcontroller_GcSurfaceView_nativeTouch (JNIEnv* env, jobject thiz,
                                                              jint pointerId, jint action,
                                                              jint /*actionIndex*/,
                                                              jfloat x, jfloat y,
                                                              jlong /*eventTimeMs*/, jlong dispatchLagMs,
                                                              jint /*pointerCount*/)
{
    ensureHost (env, thiz)->touch (static_cast<int> (pointerId), static_cast<int> (action),
                                   static_cast<float> (x), static_cast<float> (y),
                                   static_cast<long long> (dispatchLagMs));
}

JNIEXPORT void JNICALL
Java_uk_steveveitch_gridcontroller_GcSurfaceView_nativeFrame (JNIEnv* env, jobject thiz,
                                                               jlong /*frameTimeNanos*/)
{
    ensureHost (env, thiz)->frame();
}

JNIEXPORT void JNICALL
Java_uk_steveveitch_gridcontroller_GcSurfaceView_nativePoll (JNIEnv* env, jobject thiz)
{
    ensureHost (env, thiz)->poll();
}

JNIEXPORT void JNICALL
Java_uk_steveveitch_gridcontroller_GcSurfaceView_nativeText (JNIEnv* env, jobject thiz, jstring text)
{
    ensureHost (env, thiz)->text (env, text);
}

JNIEXPORT void JNICALL
Java_uk_steveveitch_gridcontroller_GcSurfaceView_nativeKey (JNIEnv* env, jobject thiz, jint code)
{
    ensureHost (env, thiz)->key (static_cast<int> (code));
}
}
} // namespace gc::shell::android

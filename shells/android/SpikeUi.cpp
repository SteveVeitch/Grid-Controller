// Story 2 — the on-device JUCE UI spike (throwaway measurement code; NOT the
// start of the shared ui/ tree — that starts with the first UI story, gated on
// this spike's outcome, spine Deferred).
//
// What it measures on the Fold7 (all lines under the "GridController" logcat tag):
//
//  * Frame pacing: a continuously repainting component; per-frame paint deltas
//    are accumulated over fixed windows and logged as Hz + mean/min/max delta
//    plus the count of long frames (AD-3 thread inventory: paint runs on the
//    Android UI thread, the poll timer runs on the JUCE message thread).
//  * What JUCE 9.0.6 delivers: Display::verticalFrequencyHz (the refresh rate
//    JUCE exposes — the Android side may or may not fill it), user/logical/
//    physical bounds, scale, and the edge-to-edge insets (safeAreaInsets,
//    keyboardInsets) that targetSdk 37 enforces. Logged only on change.
//  * Fold reflow: JUCE resize callbacks (component resized) while the activity
//    survives the fold — the manifest's configChanges keeps it alive (AD-2).
//    The Java MainActivity logs the activity lifecycle (recreation detection),
//    Display.getRefreshRate(), onConfigurationChanged and the Android insets.
//
// The audio wiring mirrors shells/windows/main.cpp: services -> port -> tone
// prepare -> open, then a poll loop; close + summary log on shutdown.
#include <juce_gui_basics/juce_gui_basics.h>

#include <array>
#include <cmath>

#include "AudioPort.h"
#include "PlatformServices.h"

#include "Constants.h"
#include "io/IAudioIoPort.h"
#include "io/IPlatformServicesPort.h"
#include "io/TestToneSource.h"

namespace gc::shell::android
{
using gc::core::io::AudioStreamConfig;
using gc::core::io::LogSeverity;
using gc::core::io::PortStatus;

namespace
{
//==============================================================================
// The throwaway spike component. setOpaque + a 240 Hz repaint request: the
// compositor paces the actual paints, so the measured deltas ARE the display
// cadence (and its stability).
//==============================================================================
class SpikeComponent final : public juce::Component
{
public:
    explicit SpikeComponent (gc::core::io::IPlatformServicesPort& servicesIn)
        : services (servicesIn), repaintTimer (*this, 240)
    {
        setOpaque (true);
    }

    void paint (juce::Graphics& g) override
    {
        recordFrame();

        // A moving bar so a human sees the display is alive; drawing stays trivial.
        const auto frame = (float) (juce::Time::getHighResolutionTicks() % 1000000000);
        const auto phase = 0.5f + 0.5f * std::sin (frame * 0.0000001f);
        g.fillAll (juce::Colour (0xff101418));
        g.setColour (juce::Colour (0xff2e8b57));
        g.fillRect (juce::Rectangle<float> (phase * (float) getWidth() - 40.0f,
                                            (float) getHeight() * 0.55f, 80.0f,
                                            (float) getHeight() * 0.15f));
        g.setColour (juce::Colours::white);
        g.setFont (24.0f);
        g.drawText ("Grid Controller - Android JUCE UI spike (story 2)", getLocalBounds(),
                    juce::Justification::centredTop);
    }

    void resized() override
    {
        // Fold/unfold mid-run: the manifest's configChanges keeps the activity
        // alive, so every reflow surfaces here as a JUCE resize callback.
        if (lastLoggedWidth != getWidth() || lastLoggedHeight != getHeight())
        {
            lastLoggedWidth = getWidth();
            lastLoggedHeight = getHeight();
            services.log (LogSeverity::info,
                          juce::String::formatted ("spike fold-reflow: component resized to %d x %d logical px",
                                                   lastLoggedWidth, lastLoggedHeight));
        }
    }

private:
    class RepaintRequestTimer final : private juce::Timer
    {
    public:
        RepaintRequestTimer (juce::Component& ownerIn, int hz)
            : owner (ownerIn)
        {
            startTimerHz (hz);
        }

        ~RepaintRequestTimer() override { stopTimer(); }

    private:
        void timerCallback() override
        {
            // JUCE message thread: request a repaint; the compositor decides
            // when the paint actually happens (display-rate pacing).
            owner.repaint();
        }

        juce::Component& owner;
    };

    void recordFrame()
    {
        const auto now = juce::Time::getHighResolutionTicks();

        if (lastPaintTicks == 0)
        {
            lastPaintTicks = now;
            windowStartTicks = now;
            return;
        }

        const double deltaMs = juce::Time::highResolutionTicksToSeconds (now - lastPaintTicks) * 1000.0;
        lastPaintTicks = now;

        if (frameCount < (int) frameDeltas.size())
            frameDeltas[(size_t) frameCount] = deltaMs;
        ++frameCount;
        deltaSumMs += deltaMs;

        if (frameCount == (int) frameDeltas.size())
            logFrameWindow (now);
    }

    void logFrameWindow (juce::int64 nowTicks)
    {
        const double meanDeltaMs = deltaSumMs / (double) frameCount;
        double minDeltaMs = 1.0e9;
        double maxDeltaMs = 0.0;
        int longFrames = 0;

        for (const double delta : frameDeltas)
        {
            minDeltaMs = juce::jmin (minDeltaMs, delta);
            maxDeltaMs = juce::jmax (maxDeltaMs, delta);

            if (delta > meanDeltaMs * 1.5)
                ++longFrames;
        }

        const double windowMs = juce::Time::highResolutionTicksToSeconds (nowTicks - windowStartTicks) * 1000.0;

        services.log (LogSeverity::info,
                      juce::String::formatted ("spike frame pacing: %d frames in %.0f ms = %.1f Hz"
                                               " (mean %.2f ms, min %.2f ms, max %.2f ms;"
                                               " %d frames > 1.5x mean)",
                                               frameCount, windowMs, frameCount * 1000.0 / windowMs,
                                               meanDeltaMs, minDeltaMs, maxDeltaMs, longFrames));

        frameCount = 0;
        deltaSumMs = 0.0;
        windowStartTicks = nowTicks;
    }

    gc::core::io::IPlatformServicesPort& services;
    RepaintRequestTimer repaintTimer;

    juce::int64 lastPaintTicks = 0;
    juce::int64 windowStartTicks = 0;
    int frameCount = 0;
    double deltaSumMs = 0.0;
    std::array<double, 240> frameDeltas {};   // preallocated ring of one statistics window

    int lastLoggedWidth = -1;
    int lastLoggedHeight = -1;
};

//==============================================================================
// Drives the poll loop on the JUCE message thread (the shell-owned,
// polling-based device-change detection, AD-12) and logs what JUCE delivers for
// the display (refresh rate, bounds, insets) — only on change.
//==============================================================================
class SpikePollLoop final : private juce::Timer
{
public:
    SpikePollLoop (gc::core::io::IPlatformServicesPort& servicesIn, AaudioAudioPort& audioPortIn)
        : services (servicesIn), audioPort (audioPortIn)
    {
        startTimer (100); // the windows shell's poll cadence
    }

    ~SpikePollLoop() override { stopTimer(); }

    void timerCallback() override
    {
        const PortStatus poll = audioPort.pollDeviceChange();
        if (! poll.ok)
        {
            services.log (LogSeverity::error, "device poll: " + poll.reason);
        }
        else if (poll.reason.isNotEmpty() && poll.reason != lastPollReason)
        {
            // Surface poll-status changes once; unchanged polls stay quiet.
            services.log (LogSeverity::info, poll.reason);
            lastPollReason = poll.reason;
        }

        logDisplaySnapshotIfChanged();
    }

private:
    static juce::String describeInsets (const juce::BorderSize<int>& insets)
    {
        return juce::String::formatted ("L=%d T=%d R=%d B=%d",
                                        insets.getLeft(), insets.getTop(),
                                        insets.getRight(), insets.getBottom());
    }

    void logDisplaySnapshotIfChanged()
    {
        const auto* display = juce::Desktop::getInstance().getDisplays().getPrimaryDisplay();
        if (display == nullptr)
            return;

        const juce::String verticalHz = display->verticalFrequencyHz.has_value()
            ? juce::String (*display->verticalFrequencyHz, 1)
            : juce::String ("<null>");

        const juce::String snapshot = juce::String::formatted (
            "spike juce display: verticalFrequencyHz=%s scale=%.2f dpi=%.1f"
            " userBounds=%s logicalBounds=%s physicalBounds=%s"
            " safeAreaInsets(%s) keyboardInsets(%s)",
            verticalHz.toRawUTF8(), display->scale, display->dpi,
            display->userBounds.toString().toRawUTF8(),
            display->logicalBounds.toString().toRawUTF8(),
            display->physicalBounds.toString().toRawUTF8(),
            describeInsets (display->safeAreaInsets).toRawUTF8(),
            describeInsets (display->keyboardInsets).toRawUTF8());

        if (snapshot != lastSnapshot)
        {
            services.log (LogSeverity::info, snapshot);
            lastSnapshot = snapshot;
        }
    }

    gc::core::io::IPlatformServicesPort& services;
    AaudioAudioPort& audioPort;
    juce::String lastPollReason;
    juce::String lastSnapshot;
};
} // namespace

//==============================================================================
class SpikeApplication final : public juce::JUCEApplication
{
public:
    const juce::String getApplicationName() override       { return JUCE_APPLICATION_NAME_STRING; }
    const juce::String getApplicationVersion() override    { return JUCE_APPLICATION_VERSION_STRING; }
    bool moreThanOneInstanceAllowed() override             { return true; }

    void initialise (const juce::String& commandLine) override
    {
        juce::ignoreUnused (commandLine);

        services.log (LogSeverity::info,
                      "grid-controller android shell - story 2 (bring-up and on-device JUCE UI spike)");
        services.log (LogSeverity::info,
                      juce::String ("app data directory: ") + services.appDataDirectory());

        // The engine outlives the UI (AD-2): the port is owned here, not by the
        // Activity/Window, so configuration changes re-attach without touching
        // the stream.
        tone.prepare (gc::core::kDefaultSampleRateHz, gc::core::kTestToneAmplitude);

        mainWindow.reset (new MainWindow (services));

        gc::core::io::AudioStreamConfig config;
        config.sampleRate = gc::core::kDefaultSampleRateHz;
        config.requestedBufferFrames = gc::core::kMaxBufferFrames;
        config.outputChannels = 2;

        const auto opened = audioPort.open (config, tone);
        if (! opened.status.ok)
        {
            services.log (LogSeverity::error, "could not open any audio stream: " + opened.status.reason);
        }

        // The poll loop runs regardless of the open outcome: it is the shell's
        // device-change detection (AD-12) and it keeps the spike diagnostics
        // (display/inset snapshots) alive even while no stream is open
        // (pollDeviceChange() is safe with no stream: "nothing to poll").
        pollLoop.reset (new SpikePollLoop (services, audioPort));
    }

    void shutdown() override
    {
        pollLoop.reset();

        audioPort.close();
        services.log (LogSeverity::info,
                      juce::String ("spike shut down after ")
                          + juce::String ((std::int64_t) audioPort.renderedSamplePosition())
                          + " rendered samples");
    }

    void systemRequestedQuit() override
    {
        quit();
    }

    void anotherInstanceStarted (const juce::String& commandLine) override
    {
        juce::ignoreUnused (commandLine);
    }

private:
    class MainWindow final : public juce::DocumentWindow
    {
    public:
        explicit MainWindow (gc::core::io::IPlatformServicesPort& servicesIn)
            : DocumentWindow (juce::String (JUCE_APPLICATION_NAME_STRING),
                              juce::Desktop::getInstance().getDefaultLookAndFeel()
                                                          .findColour (backgroundColourId),
                              allButtons)
        {
            setUsingNativeTitleBar (false);
            setContentOwned (new SpikeComponent (servicesIn), true);

           #if JUCE_IOS || JUCE_ANDROID
            setFullScreen (true);
           #else
            setResizable (true, true);
            centreWithSize (getWidth(), getHeight());
           #endif

            setVisible (true);
        }

        void closeButtonPressed() override
        {
            getInstance()->systemRequestedQuit();
        }

    private:
        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MainWindow)
    };

    AndroidPlatformServices services;
    AaudioAudioPort audioPort { services };
    gc::core::io::TestToneSource tone;
    std::unique_ptr<MainWindow> mainWindow;
    std::unique_ptr<SpikePollLoop> pollLoop;
};
} // namespace gc::shell::android

//==============================================================================
// This macro generates the createInstance hook JUCE's Android lifecycle
// machinery calls (juce_Messaging_android.cpp) when the activity resumes.
START_JUCE_APPLICATION (gc::shell::android::SpikeApplication)

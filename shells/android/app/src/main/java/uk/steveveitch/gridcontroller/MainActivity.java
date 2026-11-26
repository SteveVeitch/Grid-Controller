package uk.steveveitch.gridcontroller;

import android.app.Activity;
import android.content.res.Configuration;
import android.graphics.Insets;
import android.graphics.Rect;
import android.hardware.display.DisplayManager;
import android.os.Bundle;
import android.util.Log;
import android.view.Display;
import android.view.WindowInsets;
import android.view.WindowMetrics;

// Story 2 spike activity glue. All Android-side measurements the spike needs are
// logged here under the GridController tag (adb logcat -s GridController):
//
//  * lifecycle: onCreate/onDestroy reveal whether the activity is RECREATED on
//    fold/unfold (AD-2 says the manifest's configChanges must prevent that);
//  * Display.getRefreshRate() — the value Android reports, alongside the JUCE
//    Display::verticalFrequencyHz the C++ spike logs;
//  * edge-to-edge insets (targetSdk 37 enforces them): read through WindowMetrics
//    at lifecycle/configuration changes rather than an OnApplyWindowInsetsListener,
//    because JUCE's ComponentPeer attaches its own listener to the decor view and
//    the last-set listener would silently clobber the other.
//
// Note JUCE 9.0.6 does NOT need JuceActivity as a parent: the app lifecycle runs
// through com.rmsl.juce.JuceApp + JUCE's ActivityLifecycleCallbacks, and JUCE
// discovers the main activity via the MAIN intent filter. Extending JuceActivity
// would additionally require the push-notification native glue (it calls private
// native methods on resume), which this story deliberately does not pull in.
public class MainActivity extends Activity
{
    private static final String TAG = "GridController";

    private int lastLoggedInsetTop = -1;
    private int lastLoggedInsetBottom = -1;
    private int lastLoggedInsetLeft = -1;
    private int lastLoggedInsetRight = -1;

    @Override
    protected void onCreate (Bundle savedInstanceState)
    {
        Log.i (TAG, "activity lifecycle: onCreate instance=" + System.identityHashCode (this)
                    + " (a second onCreate without an app kill means the activity was RECREATED)");
        super.onCreate (savedInstanceState);

        // Edge-to-edge (JuceActivity.initEdgeToEdge equivalent for API 35+).
        getWindow().setDecorFitsSystemWindows (false);
        getWindow().setNavigationBarContrastEnforced (false);

        logDisplaySnapshot ("onCreate");
        logInsetSnapshot ("onCreate");
    }

    @Override
    protected void onResume()
    {
        super.onResume();
        Log.i (TAG, "activity lifecycle: onResume");
        logDisplaySnapshot ("onResume");
        logInsetSnapshot ("onResume");
    }

    @Override
    protected void onPause()
    {
        Log.i (TAG, "activity lifecycle: onPause");
        super.onPause();
    }

    @Override
    protected void onDestroy()
    {
        Log.i (TAG, "activity lifecycle: onDestroy (playback must not depend on this)");
        super.onDestroy();
    }

    @Override
    public void onConfigurationChanged (Configuration newConfig)
    {
        super.onConfigurationChanged (newConfig);

        // Fold/unfold mid-run lands here (configChanges covers the changes) —
        // the activity is not recreated and the spike records what each surface
        // delivers. Playback continues through the AAudio stream.
        Log.i (TAG, "activity onConfigurationChanged: " + describeConfiguration (newConfig));

        logDisplaySnapshot ("onConfigurationChanged");
        logInsetSnapshot ("onConfigurationChanged");
    }

    //==============================================================================
    private void logDisplaySnapshot (String when)
    {
        final Display display = getSystemService (DisplayManager.class)
                                    .getDisplay (Display.DEFAULT_DISPLAY);

        if (display == null)
        {
            Log.i (TAG, when + ": display=unavailable");
            return;
        }

        final Rect bounds = getWindowManager().getCurrentWindowMetrics().getBounds();

        Log.i (TAG, when + ": display id=" + display.getDisplayId()
                    + " refreshRate=" + display.getRefreshRate() + " Hz"
                    + " size=" + bounds.width() + "x" + bounds.height()
                    + " densityDpi=" + getResources().getConfiguration().densityDpi
                    + " rotation=" + display.getRotation());
    }

    private void logInsetSnapshot (String when)
    {
        final WindowMetrics windowMetrics = getWindowManager().getCurrentWindowMetrics();
        final WindowInsets windowInsets = windowMetrics.getWindowInsets();

        final Insets systemBars = windowInsets.getInsets (WindowInsets.Type.systemBars());
        final Insets cutout = windowInsets.getInsets (WindowInsets.Type.displayCutout());
        final Rect bounds = windowMetrics.getBounds();

        final int left   = Math.max (systemBars.left,   cutout.left);
        final int top    = Math.max (systemBars.top,    cutout.top);
        final int right  = Math.max (systemBars.right,  cutout.right);
        final int bottom = Math.max (systemBars.bottom, cutout.bottom);

        final boolean changed = top != lastLoggedInsetTop || bottom != lastLoggedInsetBottom
                             || left != lastLoggedInsetLeft || right != lastLoggedInsetRight;

        if (! changed)
            return;

        lastLoggedInsetLeft = left;
        lastLoggedInsetTop = top;
        lastLoggedInsetRight = right;
        lastLoggedInsetBottom = bottom;

        Log.i (TAG, when + ": insets (systemBars|displayCutout, px) L=" + left
                    + " T=" + top + " R=" + right + " B=" + bottom
                    + " windowBounds=" + bounds.toShortString());
    }

    private static String describeConfiguration (Configuration config)
    {
        return "orientation=" + config.orientation
             + " screenLayout=" + (config.screenLayout & Configuration.SCREENLAYOUT_SIZE_MASK)
             + " smallestScreenWidthDp=" + config.smallestScreenWidthDp
             + " screenWidthDp=" + config.screenWidthDp
             + " screenHeightDp=" + config.screenHeightDp;
    }
}

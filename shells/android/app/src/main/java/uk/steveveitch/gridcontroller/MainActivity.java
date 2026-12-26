package uk.steveveitch.gridcontroller;

import android.Manifest;
import android.app.Activity;
import android.content.ClipData;
import android.content.Context;
import android.content.Intent;
import android.content.pm.PackageManager;
import android.content.res.Configuration;
import android.graphics.Insets;
import android.graphics.Rect;
import android.hardware.display.DisplayManager;
import android.media.AudioAttributes;
import android.media.AudioDeviceInfo;
import android.media.AudioFocusRequest;
import android.media.AudioManager;
import android.net.Uri;
import android.os.Bundle;
import android.provider.DocumentsContract;
import android.provider.OpenableColumns;
import android.database.Cursor;
import android.os.Handler;
import android.os.Looper;
import android.os.SystemClock;
import android.provider.Settings;
import android.util.Log;
import android.view.Display;
import android.view.MotionEvent;
import android.view.ScaleGestureDetector;
import android.view.View;
import android.view.WindowInsets;
import android.view.WindowManager;
import android.view.WindowMetrics;

import java.util.ArrayList;

// Story 2 spike activity glue; story 49 (Epic 3 P4, D49-a): the production
// Android activity. The content view is our own GcSurfaceView, the packaged
// native library (libgridcontroller.so) is loaded here and the Activity's
// lifecycle events cross into the C++ shell through nativeShellLifecycle. All
// Android-side measurements are logged here under the GridController tag
// (adb logcat -s GridController):
//
//  * lifecycle: onCreate/onDestroy reveal whether the activity is RECREATED on
//    fold/unfold (AD-2 says the manifest's configChanges must prevent that);
//  * Display.getRefreshRate() - the value Android reports;
//  * edge-to-edge insets (targetSdk 37 enforces them): read through WindowMetrics
//    at lifecycle/configuration changes;
//  * SAF picker results, audio focus, share-sheet URIs, keep-screen-on and the
//    pinch gesture bridge.
public class MainActivity extends Activity
{
    private static final String TAG = "GridController";

    static
    {
        // Story 49 (Epic 3 P4, D49-a): the shell loads its own library.
        System.loadLibrary ("gridcontroller");
    }

    // Story 49 (D49-a/d): the shell lifecycle events the native bridge answers.
    private static final int SHELL_CREATED = 0;
    private static final int SHELL_SUSPENDED = 1;
    private static final int SHELL_DESTROYED = 2;
    private static final int SHELL_QUIT = 3;

    // Story 49: the production SurfaceView hosting the shared UI.
    private GcSurfaceView surfaceView = null;

    private int lastLoggedInsetTop = -1;
    private int lastLoggedInsetBottom = -1;
    private int lastLoggedInsetLeft = -1;
    private int lastLoggedInsetRight = -1;

    // The OS's reserved bottom area (the One UI navigation bar / unfolded
    // taskbar overlays an edge-to-edge window). The C++ session moves the
    // whole strip layout above it so the tabs stay tappable. Polled at 2 Hz
    // while resumed because the taskbar can show/hide without a configuration
    // change (WindowMetrics alone reports 0 here).
    private int lastSafeAreaTopPx = -1;
    private int lastSafeAreaBottomPx = -1;
    private final Handler safeAreaHandler = new Handler (Looper.getMainLooper());
    private final Runnable safeAreaPoll = new Runnable()
    {
        @Override public void run()
        {
            reportSafeAreaInsets();
            safeAreaHandler.postDelayed (this, 500);
        }
    };

    // Story 17 (CAP-14/D1): the display-move trigger. A fold swaps the
    // activity's display; this listener reports it so the C++ shell can
    // re-layout through surfaceChanged. The activity itself is never recreated
    // (the manifest's configChanges).
    private DisplayManager displayManager = null;
    private DisplayManager.DisplayListener displayListener = null;

    // Story 17 (AD-25): audio focus. Playback requests GAIN when it starts and
    // abandons it when it stops; a loss pauses (never auto-resumes).
    private AudioManager audioManager = null;
    private AudioFocusRequest focusRequest = null;
    private boolean hasAudioFocus = false;

    //==========================================================================
    // Keep-screen-on (owner request 2026-12-25). While Grid Controller is in
    // the foreground and not completely idle, hold FLAG_KEEP_SCREEN_ON on this
    // window so the OS screen timeout never cuts a session short; drop the flag
    // when the app has had no touch and no active work (transport playing or a
    // mic capture running) for longer than the user's own screen-timeout
    // setting. The flag lives only on this window and the system timeout
    // setting is never modified, so closing the app reverts to it.
    //==========================================================================
    private static final long keepScreenMinIdleGraceMs = 30_000L;
    private boolean keepScreenForeground = false;
    private boolean keepScreenOnApplied = false;
    private boolean appWorkActive = false;
    private long lastTouchActivityMs = 0L;
    // Story 37 follow-up QA: the screen-timeout read is cached (refreshed on
    // resume and by the 500 ms poll) - never a Settings IPC on the touch path.
    private long cachedScreenOffTimeoutMs = 30000L;
    private final int[] decorLocation = new int[2];
    // Story 37 follow-up QA: the work state survives an Activity recreation
    // (stored statically and applied in onResume) so the flag is never lost.
    private static volatile boolean pendingAppWorkActive = false;
    private final Handler keepScreenHandler = new Handler (Looper.getMainLooper());
    private final Runnable keepScreenPoll = new Runnable()
    {
        @Override public void run()
        {
            refreshScreenOffTimeout();
            updateKeepScreenOn();
            keepScreenHandler.postDelayed (this, 500);
        }
    };

    private void refreshScreenOffTimeout()
    {
        try
        {
            cachedScreenOffTimeoutMs = Settings.System.getInt (getContentResolver(),
                                                               Settings.System.SCREEN_OFF_TIMEOUT, 30000);
        }
        catch (Exception e)
        {
            // keep the last known value
        }
    }

    //==========================================================================
    // Pinch bridge (2026-12-25, F166 hands-check). A ScaleGestureDetector over
    // every window touch forwards the incremental scale and the focal point to
    // the C++ side, which hands it to the shared Root magnify path so the Steps
    // grid zoom and the sample editor waveform zoom fire from a touch pinch.
    //==========================================================================
    private ScaleGestureDetector pinchDetector = null;
    private long pinchEventTimeMs = 0L;

    @Override
    public boolean dispatchTouchEvent (MotionEvent ev)
    {
        if (ev != null)
        {
            lastTouchActivityMs = SystemClock.uptimeMillis();
            updateKeepScreenOn();
            if (pinchDetector != null)
            {
                pinchEventTimeMs = ev.getEventTime();
                pinchDetector.onTouchEvent (ev);
            }
        }
        return super.dispatchTouchEvent (ev);
    }

    private long screenOffTimeoutMs()
    {
        return cachedScreenOffTimeoutMs > 0L ? cachedScreenOffTimeoutMs : 30000L;
    }

    private void updateKeepScreenOn()
    {
        final long now = SystemClock.uptimeMillis();
        final long idleGrace = Math.max (keepScreenMinIdleGraceMs, screenOffTimeoutMs());
        final boolean recentlyTouched = lastTouchActivityMs > 0L && (now - lastTouchActivityMs) < idleGrace;
        final boolean want = keepScreenForeground && (appWorkActive || recentlyTouched);
        if (want == keepScreenOnApplied || getWindow() == null)
            return;
        keepScreenOnApplied = want;
        if (want)
            getWindow().addFlags (WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        else
            getWindow().clearFlags (WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        Log.i (TAG, "keep screen on: " + (want ? "on" : "off")
                    + (want && appWorkActive ? " (transport/capture active)" : "")
                    + " - window flag only; the system screen timeout is untouched");
    }

    @SuppressWarnings ("unused")
    public static void setAppWorkActive (boolean active)
    {
        pendingAppWorkActive = active;
        final MainActivity activity = currentActivity instanceof MainActivity
                                          ? (MainActivity) currentActivity : null;
        if (activity == null || activity.appWorkActive == active)
            return;
        activity.appWorkActive = active;
        activity.updateKeepScreenOn();
    }

    @Override
    protected void onCreate (Bundle savedInstanceState)
    {
        Log.i (TAG, "activity lifecycle: onCreate instance=" + System.identityHashCode (this)
                    + " (a second onCreate without an app kill means the activity was RECREATED)");

        // The automated latency leg is opt-in (2026-12-05): read the launch
        // intent's `latency_leg` extra BEFORE the shell creates the session
        // (the native library is loaded at class init, so the call is safe
        // here). A plain launch is silent; the story-19 acceptance run passes
        // `--ez latency_leg true`.
        final boolean latencyLeg = getIntent() != null && getIntent().getBooleanExtra ("latency_leg", false);
        setLatencyLegEnabled (latencyLeg);
        Log.i (TAG, "latency leg: " + (latencyLeg ? "ENABLED (60 s measurement)" : "off (opt-in: --ez latency_leg true)"));

        // The startup diagnostic smokes (story-4 consume, story-16a pack) are
        // opt-in too (2026-12-10): a plain launch skips both, so app start is
        // not a self-test run. Diagnostics pass `--ez startup_smokes true`.
        final boolean startupSmokes = getIntent() != null && getIntent().getBooleanExtra ("startup_smokes", false);
        setStartupSmokesEnabled (startupSmokes);
        Log.i (TAG, "startup smokes: " + (startupSmokes ? "ENABLED (diagnostic)" : "off (opt-in: --ez startup_smokes true)"));

        // The story-19 acceptance leg (2026-12-12) is opt-in with a STRING mode:
        // "run" builds the scenario and plays A1-A4; "verify" (a relaunch)
        // checks the save restores (A7). Read before the shell starts.
        final String acceptanceLeg = getIntent() != null ? getIntent().getStringExtra ("acceptance_leg") : null;
        setAcceptanceLegMode (acceptanceLeg == null ? "off" : acceptanceLeg);
        Log.i (TAG, "acceptance leg: " + (acceptanceLeg == null ? "off (opt-in: --es acceptance_leg run|verify)" : acceptanceLeg));

        super.onCreate (savedInstanceState);

        // Story 49: the default Activity ActionBar would overlay the shared UI's
        // top band (the edge-to-edge surface starts at the display top).
        if (getActionBar() != null)
            getActionBar().hide();

        // Edge-to-edge on API 35+.
        getWindow().setDecorFitsSystemWindows (false);
        getWindow().setNavigationBarContrastEnforced (false);

        // Story 49 (Epic 3 P4): the production SurfaceView hosts the shared UI;
        // the packaged library loads the C++ shell at the create bridge below.
        surfaceView = new GcSurfaceView (this);
        setContentView (surfaceView);

        // Story 11 (CAP-3): the runtime RECORD_AUDIO request. The manifest
        // declares the permission; the grant is the runtime's. The C++ capture
        // side never asks — it only ever sees the capture open's failure
        // reason (AaudioCapturePort names it when the grant is absent), so the
        // request happens here, at launch, and the result is logged under the
        // GridController tag. A refusal keeps the app fully usable except the
        // mic capture card, which shows the disabled state naming it.
        ensureMicPermission();

        currentActivity = this;
        // Story 49: the Activity's create bridge starts (or re-attaches to) the
        // shell's session; the engine survives configuration changes (AD-2).
        nativeShellLifecycle (SHELL_CREATED, getApplicationContext(), surfaceView);
        logDisplaySnapshot ("onCreate");
        logInsetSnapshot ("onCreate");

        // Story 17 (D1): the display-move listener (a fold's display swap).
        displayManager = getSystemService (DisplayManager.class);
        if (displayManager != null)
        {
            displayListener = new DisplayManager.DisplayListener()
            {
                @Override public void onDisplayAdded (int displayId) {}
                @Override public void onDisplayRemoved (int displayId) {}
                @Override public void onDisplayChanged (int displayId)
                {
                    signalDisplayChange ("DisplayListener display=" + displayId);
                }
            };
            displayManager.registerDisplayListener (displayListener, null);
        }

        // Story 17 (D3): a cold share-sheet launch. The C++ side queues the
        // URIs if its session does not exist yet.
        handleShareIntent (getIntent());

        // 2026-12-25: the pinch bridge (see the pinchDetector comment above).
        pinchDetector = new ScaleGestureDetector (this, new ScaleGestureDetector.SimpleOnScaleGestureListener()
        {
            @Override public boolean onScale (ScaleGestureDetector detector)
            {
                final float factor = detector.getScaleFactor();
                if (Float.isFinite (factor) && factor > 0.0f)
                {
                    if (surfaceView != null)
                        surfaceView.getLocationOnScreen (decorLocation);
                    onPinchGesture (detector.getFocusX() + decorLocation[0],
                                    detector.getFocusY() + decorLocation[1],
                                    pinchEventTimeMs, factor);
                }
                return true;
            }
        });
        pinchDetector.setQuickScaleEnabled (false);
        pinchDetector.setStylusScaleEnabled (false);
    }

    @Override
    protected void onNewIntent (Intent intent)
    {
        super.onNewIntent (intent);
        setIntent (intent);
        // Story 17 (D3): a warm share (singleTask routes it here).
        handleShareIntent (intent);
    }

    @Override
    protected void onDestroy()
    {
        Log.i (TAG, "activity lifecycle: onDestroy (playback must not depend on this)");
        if (displayManager != null && displayListener != null)
            displayManager.unregisterDisplayListener (displayListener);
        displayListener = null;
        displayManager = null;
        abandonAudioFocus();
        nativeShellLifecycle (SHELL_DESTROYED, null, null);
        currentActivity = null;
        super.onDestroy();
    }

    @Override
    protected void onResume()
    {
        super.onResume();
        Log.i (TAG, "activity lifecycle: onResume");
        logDisplaySnapshot ("onResume");
        logInsetSnapshot ("onResume");
        reportSafeAreaInsets();
        safeAreaHandler.removeCallbacks (safeAreaPoll);
        safeAreaHandler.postDelayed (safeAreaPoll, 500);

        // 2026-12-25: keep-screen-on (window flag only, see the fields above).
        keepScreenForeground = true;
        appWorkActive = pendingAppWorkActive;
        refreshScreenOffTimeout();
        lastTouchActivityMs = SystemClock.uptimeMillis();
        keepScreenHandler.removeCallbacks (keepScreenPoll);
        keepScreenHandler.post (keepScreenPoll);
    }

    @Override
    protected void onPause()
    {
        Log.i (TAG, "activity lifecycle: onPause");
        // AD-25: backgrounding finalises an open mic take in the shell.
        nativeShellLifecycle (SHELL_SUSPENDED, null, null);
        safeAreaHandler.removeCallbacks (safeAreaPoll);
        keepScreenForeground = false;
        keepScreenHandler.removeCallbacks (keepScreenPoll);
        updateKeepScreenOn();
        super.onPause();
    }


    @Override
    public void onConfigurationChanged (Configuration newConfig)
    {
        super.onConfigurationChanged (newConfig);

        // Fold/unfold mid-run lands here (configChanges covers the changes) —
        // the activity is not recreated; the surface's surfaceChanged event
        // re-lays out the shared UI and playback continues through the AAudio
        // stream.
        Log.i (TAG, "activity onConfigurationChanged: " + describeConfiguration (newConfig));

        logDisplaySnapshot ("onConfigurationChanged");
        logInsetSnapshot ("onConfigurationChanged");
        signalDisplayChange ("onConfigurationChanged");
    }

    //==============================================================================
    // Story 17 (CAP-14/D1): the display-move signal. surfaceChanged is the
    // layout/fold signal; every signal is also logged with the activity/decor
    // display ids so the Fold7 leg can tell an activity that moved from an
    // activity that did not (risk R2).
    //==============================================================================
    private void signalDisplayChange (String when)
    {
        final Display display = getDisplay();
        final int displayId = display != null ? display.getDisplayId() : -1;
        final Rect bounds = getWindowManager().getCurrentWindowMetrics().getBounds();
        final float density = getResources().getDisplayMetrics().density;
        int decorDisplayId = -1;
        if (getWindow() != null && getWindow().getDecorView() != null
            && getWindow().getDecorView().getDisplay() != null)
            decorDisplayId = getWindow().getDecorView().getDisplay().getDisplayId();
        Log.i (TAG, "display change (" + when + "): activity display=" + displayId
                    + " decor display=" + decorDisplayId + " bounds=" + bounds.width() + "x" + bounds.height()
                    + " density=" + density);
        onDisplayChanged (displayId, bounds.width(), bounds.height(), density);
    }

    //==============================================================================
    // Story 17 (AD-25/D2): the playback foreground service + audio focus.
    // Called from the C++ shell on the transport's playing transitions.
    //==============================================================================
    @SuppressWarnings ("unused")
    public static void startPlaybackService()
    {
        final Activity activity = currentActivity;
        if (activity == null)
        {
            Log.i (TAG, "playback service: no activity (not started)");
            return;
        }
        PlaybackService.start (activity);
    }

    @SuppressWarnings ("unused")
    public static void stopPlaybackService()
    {
        final Activity activity = currentActivity;
        if (activity != null)
            PlaybackService.stop (activity);
    }

    @SuppressWarnings ("unused")
    public static void requestAudioFocus()
    {
        final MainActivity activity = currentActivity instanceof MainActivity
                                          ? (MainActivity) currentActivity : null;
        if (activity == null)
            return;
        final AudioManager manager = activity.getSystemService (AudioManager.class);
        if (manager == null)
        {
            Log.i (TAG, "audio focus: no AudioManager (focus not requested)");
            return;
        }
        activity.audioManager = manager;
        final AudioAttributes attributes = new AudioAttributes.Builder()
            .setUsage (AudioAttributes.USAGE_MEDIA)
            .setContentType (AudioAttributes.CONTENT_TYPE_MUSIC)
            .build();
        activity.focusRequest = new AudioFocusRequest.Builder (AudioManager.AUDIOFOCUS_GAIN)
            .setAudioAttributes (attributes)
            .setWillPauseWhenDucked (false)
            .setOnAudioFocusChangeListener (change ->
            {
                if (change == AudioManager.AUDIOFOCUS_GAIN)
                {
                    // AD-25: a gain never auto-resumes — the user presses play.
                    Log.i (TAG, "audio focus: gained (playback does not auto-resume)");
                    return;
                }
                if (change == AudioManager.AUDIOFOCUS_LOSS_TRANSIENT_CAN_DUCK)
                {
                    Log.i (TAG, "audio focus: transient-can-duck (ignored)");
                    return;
                }
                final int kind = change == AudioManager.AUDIOFOCUS_LOSS_TRANSIENT ? 2 : 1;
                Log.i (TAG, "audio focus: LOST (" + kind + ") — pausing playback, position preserved (AD-25)");
                onAudioFocusLost (kind);
            })
            .build();
        final int result = manager.requestAudioFocus (activity.focusRequest);
        activity.hasAudioFocus = result == AudioManager.AUDIOFOCUS_REQUEST_GRANTED;
        Log.i (TAG, "audio focus: request " + (activity.hasAudioFocus ? "GRANTED" : "DENIED")
                    + " (a denial is treated as a loss)");
        if (! activity.hasAudioFocus)
            onAudioFocusLost (1);
    }

    @SuppressWarnings ("unused")
    public static void abandonAudioFocus()
    {
        final MainActivity activity = currentActivity instanceof MainActivity
                                          ? (MainActivity) currentActivity : null;
        if (activity == null || activity.audioManager == null || activity.focusRequest == null)
            return;
        activity.audioManager.abandonAudioFocusRequest (activity.focusRequest);
        activity.hasAudioFocus = false;
        Log.i (TAG, "audio focus: abandoned (transport stopped)");
    }

    //==============================================================================
    // Story 17 (D3): the share-sheet receive. ACTION_SEND / SEND_MULTIPLE /
    // VIEW collect their URIs here and hand them to the C++ side, which feeds
    // the ONE importer through the existing SAF read path (never a second
    // importer). The C++ side queues until the session exists.
    //==============================================================================
    private void handleShareIntent (Intent intent)
    {
        if (intent == null)
            return;
        final String action = intent.getAction();
        if (! Intent.ACTION_SEND.equals (action) && ! Intent.ACTION_SEND_MULTIPLE.equals (action)
            && ! Intent.ACTION_VIEW.equals (action))
            return;

        final ArrayList<Uri> uris = new ArrayList<>();
        if (intent.getData() != null)
            uris.add (intent.getData());
        final ClipData clip = intent.getClipData();
        if (clip != null)
            for (int i = 0; i < clip.getItemCount(); ++i)
                if (clip.getItemAt (i).getUri() != null)
                    uris.add (clip.getItemAt (i).getUri());

        if (uris.isEmpty())
        {
            Log.i (TAG, "share receive: " + action + " carried no URI (nothing imported)");
            return;
        }

        final int flags = intent.getFlags();
        final String[] uriStrings = new String[uris.size()];
        final String[] names = new String[uris.size()];
        for (int i = 0; i < uris.size(); ++i)
        {
            final Uri uri = uris.get(i);
            uriStrings[i] = uri.toString();
            names[i] = displayNameFor (uri);
            // Take a persistable read grant when the intent offers one, so a
            // slow import never loses the document.
            if ((flags & Intent.FLAG_GRANT_PERSISTABLE_URI_PERMISSION) != 0)
            {
                try
                {
                    getContentResolver().takePersistableUriPermission (
                        uri, intent.getFlags() & Intent.FLAG_GRANT_READ_URI_PERMISSION);
                }
                catch (Exception e)
                {
                    Log.i (TAG, "share receive: no persistable grant for " + uri + " (" + e.getMessage() + ")");
                }
            }
        }
        Log.i (TAG, "share receive: " + uriStrings.length + " document(s) from " + action);
        onSharedReceived (uriStrings, names);
    }

    private String displayNameFor (Uri uri)
    {
        try (Cursor cursor = getContentResolver().query (uri, null, null, null, null))
        {
            if (cursor != null && cursor.moveToFirst())
            {
                final int index = cursor.getColumnIndex (OpenableColumns.DISPLAY_NAME);
                if (index >= 0)
                {
                    final String name = cursor.getString (index);
                    if (name != null && ! name.isEmpty())
                        return name;
                }
            }
        }
        catch (Exception e)
        {
            Log.i (TAG, "share receive: display name unavailable for " + uri + " (" + e.getMessage() + ")");
        }
        final String last = uri.getLastPathSegment();
        return last != null ? last : "shared";
    }

    /** Story 49: posted from the C++ shell when the session asks to quit (the
     *  latency leg's fail-fast contract) - deferred so the session is never
     *  destroyed inside its own poll callback. */
    @SuppressWarnings ("unused")
    public static void postShellQuit()
    {
        new Handler (Looper.getMainLooper()).post (() -> nativeShellLifecycle (SHELL_QUIT, null, null));
    }

    // The native bridges (the C++ side exports them).
    private static native void nativeShellLifecycle (int event, Context appContext, View view);
    private static native void onDisplayChanged (int displayId, int widthPx, int heightPx, float density);
    private static native void setLatencyLegEnabled (boolean enabled);
    private static native void setStartupSmokesEnabled (boolean enabled);
    private static native void setAcceptanceLegMode (String mode);
    private static native void onSafeAreaInsetsChanged (int topPx, int bottomPx, float density);
    private static native void onAudioFocusLost (int kind);
    private static native void onSharedReceived (String[] uris, String[] displayNames);
    private static native void onPinchGesture (float focusX, float focusY, long timeMs, float scaleFactor);

    //==============================================================================
    // Story 11 (CAP-3): the mic permission's runtime request + result logging.
    // One request at launch; a follow-up request (the owner re-opens the card
    // after refusing) is the Library card's disabled state naming the reason —
    // never a silent retry loop.
    //==============================================================================
    private static final int MIC_PERMISSION_REQUEST_CODE = 1103;

    private void ensureMicPermission ()
    {
        if (checkSelfPermission (Manifest.permission.RECORD_AUDIO) == PackageManager.PERMISSION_GRANTED)
        {
            Log.i (TAG, "mic permission: granted");
            return;
        }
        Log.i (TAG, "mic permission: requesting at runtime (the capture card shows the disabled state until granted)");
        requestPermissions (new String[] { Manifest.permission.RECORD_AUDIO }, MIC_PERMISSION_REQUEST_CODE);
    }

    @Override
    public void onRequestPermissionsResult (int requestCode, String[] permissions, int[] grantResults)
    {
        super.onRequestPermissionsResult (requestCode, permissions, grantResults);
        if (requestCode != MIC_PERMISSION_REQUEST_CODE)
            return;
        boolean granted = grantResults.length > 0
                       && grantResults[0] == PackageManager.PERMISSION_GRANTED;
        Log.i (TAG, "mic permission: " + (granted
                    ? "GRANTED (the capture card's record gesture opens the input stream)"
                    : "REFUSED (the capture card shows the disabled state naming it; no stream opens)"));
    }

    //==============================================================================
    // Story 16a (D1): the SAF picker glue — the Library pane's import control
    // opens ACTION_OPEN_DOCUMENT (single/multi; audio + .xpa MIME/extension
    // filters) or ACTION_OPEN_DOCUMENT_TREE (the pack-folder pick). The
    // returned documents' URIs hand over to the C++ side through the JNI
    // bridge (MainActivity.onSafPicked), feeding the existing SafReadAdapter
    // contract (read-only; writes refuse visibly — AD-11).
    //==============================================================================
    private static final int SAF_DOCUMENT_REQUEST_CODE = 11601;
    private static final int SAF_TREE_REQUEST_CODE = 11602;

    /** Called from the C++ import flow (the Library pane's import control). */
    @SuppressWarnings ("unused")
    public static void launchSafPicker (boolean tree)
    {
        final Activity activity = currentActivity;
        if (activity == null)
        {
            Log.i (TAG, "saf picker: no activity to launch from (the import control stays inert)");
            return;
        }
        final Intent intent = tree
                                  ? new Intent (Intent.ACTION_OPEN_DOCUMENT_TREE)
                                  : new Intent (Intent.ACTION_OPEN_DOCUMENT);
        if (! tree)
        {
            intent.addCategory (Intent.CATEGORY_OPENABLE);
            intent.setType ("*/*");
            intent.putExtra (Intent.EXTRA_MIME_TYPES,
                             new String[] { "audio/wav", "audio/x-wav", "audio/aiff", "audio/x-aiff",
                                            "audio/mpeg", "application/octet-stream", "application/zip" });
            intent.putExtra (Intent.EXTRA_ALLOW_MULTIPLE, true);
        }
        try
        {
            activity.startActivityForResult (intent, tree ? SAF_TREE_REQUEST_CODE
                                                          : SAF_DOCUMENT_REQUEST_CODE);
            Log.i (TAG, "saf picker: launched (tree=" + tree + ")");
        }
        catch (Exception e)
        {
            Log.i (TAG, "saf picker: the picker could not launch: " + e.getMessage());
        }
    }

    private static Activity currentActivity = null;

    //==========================================================================
    // Story 18 (AD-12/AD-21): the output-route classification glue. The C++
    // shell polls this every tenth UI tick and immediately after a reopen; the
    // ENGINE owns the playback-only gate. Classification is by the LIVE
    // stream's device id when AAudio reports one (the actual route), with the
    // attributes/default-device list as fallbacks. 0 unknown, 1 other,
    // 2 Bluetooth; a failure is unknown (treated as not-Bluetooth).
    //==========================================================================
    public static int classifyOutputRoute (int audioDeviceId)
    {
        final AudioDeviceInfo device = findOutputDevice (audioDeviceId);
        if (device == null)
            return 0;
        return isBluetoothOutputType (device.getType()) ? 2 : 1;
    }

    public static String describeOutputRoute (int audioDeviceId)
    {
        final AudioDeviceInfo device = findOutputDevice (audioDeviceId);
        if (device == null)
            return "unknown";
        return device.getProductName() != null ? device.getProductName().toString() : "unnamed";
    }

    private static AudioDeviceInfo findOutputDevice (int audioDeviceId)
    {
        final Activity activity = currentActivity;
        if (activity == null)
            return null;
        final AudioManager manager = activity.getSystemService (AudioManager.class);
        if (manager == null)
            return null;
        try
        {
            if (audioDeviceId >= 0)
            {
                // The AAudio stream's device id is the actual route — match it
                // against the connected output devices (the strongest signal).
                final AudioDeviceInfo[] outputsForId = manager.getDevices (AudioManager.GET_DEVICES_OUTPUTS);
                for (AudioDeviceInfo output : outputsForId)
                    if (output.getId() == audioDeviceId)
                        return output;
            }

            final AudioAttributes attributes = new AudioAttributes.Builder()
                .setUsage (AudioAttributes.USAGE_MEDIA)
                .setContentType (AudioAttributes.CONTENT_TYPE_MUSIC)
                .build();
            final java.util.List<AudioDeviceInfo> preferred = manager.getAudioDevicesForAttributes (attributes);
            if (preferred != null && ! preferred.isEmpty())
                return preferred.get (0);

            final AudioDeviceInfo[] outputs = manager.getDevices (AudioManager.GET_DEVICES_OUTPUTS);
            for (AudioDeviceInfo output : outputs)
                if (output.isSink())
                    return output;
        }
        catch (Exception e)
        {
            Log.i (TAG, "output route: classification failed: " + e.getMessage());
        }
        return null;
    }

    private static boolean isBluetoothOutputType (int type)
    {
        return type == AudioDeviceInfo.TYPE_BLUETOOTH_A2DP
            || type == AudioDeviceInfo.TYPE_BLUETOOTH_SCO
            || type == AudioDeviceInfo.TYPE_BLE_HEADSET
            || type == AudioDeviceInfo.TYPE_BLE_SPEAKER
            || type == AudioDeviceInfo.TYPE_BLE_BROADCAST;
    }

    @Override
    protected void onActivityResult (int requestCode, int resultCode, Intent data)
    {
        super.onActivityResult (requestCode, resultCode, data);

        // Story 39.2: the pattern-file pickers.
        if (requestCode == SAF_PATTERN_CREATE_REQUEST_CODE || requestCode == SAF_PATTERN_OPEN_REQUEST_CODE)
        {
            final boolean create = requestCode == SAF_PATTERN_CREATE_REQUEST_CODE;
            final String uri = (resultCode == RESULT_OK && data != null && data.getData() != null)
                                   ? data.getData().toString() : "";
            Log.i (TAG, "saf pattern picked: " + (uri.isEmpty() ? "cancelled" : uri) + " (create=" + create + ")");
            onSafPatternPicked (create, uri);
            return;
        }

        // Story 16: the export destinations.
        if (requestCode == SAF_CREATE_REQUEST_CODE || requestCode == SAF_EXPORT_TREE_REQUEST_CODE)
        {
            final boolean tree = requestCode == SAF_EXPORT_TREE_REQUEST_CODE;
            final String uri = (resultCode == RESULT_OK && data != null && data.getData() != null)
                                   ? data.getData().toString() : "";
            Log.i (TAG, "saf export picked: " + (uri.isEmpty() ? "cancelled" : uri) + " (tree=" + tree + ")");
            onSafExportPicked (tree, uri);
            return;
        }

        if (requestCode != SAF_DOCUMENT_REQUEST_CODE && requestCode != SAF_TREE_REQUEST_CODE)
            return;

        final boolean tree = requestCode == SAF_TREE_REQUEST_CODE;
        final ArrayList<Uri> uris = new ArrayList<>();
        if (resultCode == RESULT_OK && data != null)
        {
            if (data.getData() != null)
                uris.add (data.getData());
            else if (data.getClipData() != null)
                for (int i = 0; i < data.getClipData().getItemCount(); ++i)
                    uris.add (data.getClipData().getItemAt (i).getUri());
        }
        final String[] uriStrings = new String[uris.size()];
        for (int i = 0; i < uris.size(); ++i)
            uriStrings[i] = uris.get(i).toString();
        Log.i (TAG, "saf picker: " + uriStrings.length + " document(s) picked (tree=" + tree + ")");
        onSafPicked (tree, uriStrings);
    }

    /** The JNI bridge for the pattern-file picker results (story 39.2). */
    private static native void onSafPatternPicked (boolean create, String uri);

    //==============================================================================
    // Story 39.2: pattern-file export/import pickers. Export creates a JSON
    // document (mime application/json, the .gcpat suffix in the title); import
    // opens a document the user picks (application/json or octet-stream, the
    // manifest's existing shortcut filter admits .gcpat). The results return
    // through onSafPatternPicked and feed the shared ShellOrchestration bodies.
    //==============================================================================
    private static final int SAF_PATTERN_CREATE_REQUEST_CODE = 11605;
    private static final int SAF_PATTERN_OPEN_REQUEST_CODE = 11606;

    @SuppressWarnings ("unused")
    public static void launchSafCreatePatternDocument (String suggestedName)
    {
        final Activity activity = currentActivity;
        if (activity == null)
        {
            Log.i (TAG, "saf pattern create: no activity to launch from (the export stays inert)");
            return;
        }
        final Intent intent = new Intent (Intent.ACTION_CREATE_DOCUMENT);
        intent.addCategory (Intent.CATEGORY_OPENABLE);
        // Pattern files are JSON text but not a MIME type the providers know:
        // application/octet-stream keeps the .gcpat title intact (application/
        // json made some providers append .json to it).
        intent.setType ("application/octet-stream");
        intent.putExtra (Intent.EXTRA_TITLE, suggestedName);
        try
        {
            activity.startActivityForResult (intent, SAF_PATTERN_CREATE_REQUEST_CODE);
            Log.i (TAG, "saf pattern create: launched (" + suggestedName + ")");
        }
        catch (Exception e)
        {
            Log.i (TAG, "saf pattern create: the picker could not launch: " + e.getMessage());
        }
    }

    @SuppressWarnings ("unused")
    public static void launchSafOpenPatternDocument()
    {
        final Activity activity = currentActivity;
        if (activity == null)
        {
            Log.i (TAG, "saf pattern open: no activity to launch from (the import stays inert)");
            return;
        }
        final Intent intent = new Intent (Intent.ACTION_OPEN_DOCUMENT);
        intent.addCategory (Intent.CATEGORY_OPENABLE);
        // Pattern files arrive from providers with varied types (including
        // text/plain): accept any file and let the strict parser refuse
        // anything that is not a pattern file, visibly.
        intent.setType ("*/*");
        intent.putExtra (Intent.EXTRA_MIME_TYPES,
                         new String[] { "application/json", "application/octet-stream", "text/plain" });
        try
        {
            activity.startActivityForResult (intent, SAF_PATTERN_OPEN_REQUEST_CODE);
            Log.i (TAG, "saf pattern open: launched");
        }
        catch (Exception e)
        {
            Log.i (TAG, "saf pattern open: the picker could not launch: " + e.getMessage());
        }
    }

    /** The JNI bridge (the C++ side exports the native method). */
    private static native void onSafPicked (boolean tree, String[] uriStrings);

    //==============================================================================
    // Story 16 (CAP-13/AD-16): the export destination glue. The mix uses
    // ACTION_CREATE_DOCUMENT (one WAV the system creates at the user's chosen
    // location); stems use ACTION_OPEN_DOCUMENT_TREE and then a child document
    // per track created through DocumentsContract. The results come back
    // through the JNI bridge (onSafExportPicked), which feeds the C++ export
    // flow's SafWriteAdapter (write-only; every failure names its stage).
    //==============================================================================
    private static final int SAF_CREATE_REQUEST_CODE = 11603;
    private static final int SAF_EXPORT_TREE_REQUEST_CODE = 11604;

    /** Called from the C++ export flow for the mix. */
    @SuppressWarnings ("unused")
    public static void launchSafCreateDocument (String suggestedName)
    {
        final Activity activity = currentActivity;
        if (activity == null)
        {
            Log.i (TAG, "saf create: no activity to launch from (the export stays inert)");
            return;
        }
        final Intent intent = new Intent (Intent.ACTION_CREATE_DOCUMENT);
        intent.addCategory (Intent.CATEGORY_OPENABLE);
        intent.setType ("audio/wav");
        intent.putExtra (Intent.EXTRA_TITLE, suggestedName);
        try
        {
            activity.startActivityForResult (intent, SAF_CREATE_REQUEST_CODE);
            Log.i (TAG, "saf create: launched (" + suggestedName + ")");
        }
        catch (Exception e)
        {
            Log.i (TAG, "saf create: the picker could not launch: " + e.getMessage());
        }
    }

    /** Called from the C++ export flow for the stems' destination folder. */
    @SuppressWarnings ("unused")
    public static void launchSafExportTree()
    {
        final Activity activity = currentActivity;
        if (activity == null)
        {
            Log.i (TAG, "saf export tree: no activity to launch from (the export stays inert)");
            return;
        }
        try
        {
            activity.startActivityForResult (new Intent (Intent.ACTION_OPEN_DOCUMENT_TREE),
                                             SAF_EXPORT_TREE_REQUEST_CODE);
            Log.i (TAG, "saf export tree: launched");
        }
        catch (Exception e)
        {
            Log.i (TAG, "saf export tree: the picker could not launch: " + e.getMessage());
        }
    }

    /**
     * Called from the C++ export flow: create one child WAV document inside
     * the picked tree and return its URI (empty on failure, logged).
     */
    @SuppressWarnings ("unused")
    public static String createDocumentInTree (String treeUriString, String displayName)
    {
        final Activity activity = currentActivity;
        if (activity == null)
        {
            Log.i (TAG, "saf stem create: no activity (the stem cannot be created)");
            return "";
        }
        try
        {
            final Uri treeUri = Uri.parse (treeUriString);
            final Uri treeDocument = DocumentsContract.buildDocumentUriUsingTree (
                    treeUri, DocumentsContract.getTreeDocumentId (treeUri));
            final Uri child = DocumentsContract.createDocument (activity.getContentResolver(), treeDocument,
                                                                "audio/wav", displayName);
            if (child == null)
            {
                Log.i (TAG, "saf stem create: the provider returned no document for '" + displayName + "'");
                return "";
            }
            Log.i (TAG, "saf stem create: '" + displayName + "' created");
            return child.toString();
        }
        catch (Exception e)
        {
            Log.i (TAG, "saf stem create: '" + displayName + "' failed: " + e.getMessage());
            return "";
        }
    }

    /** The JNI bridge for the export destinations (mix document / stems tree). */
    private static native void onSafExportPicked (boolean tree, String uri);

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

    // The OS's reserved bottom area (see the fields above). The root window
    // insets report the navigation bar even when the One UI taskbar replaces it
    // and WindowMetrics says 0; `getInsetsIgnoringVisibility` keeps the
    // reserved height whether or not the bar is drawn.
    private void reportSafeAreaInsets()
    {
        final WindowInsets insets = getWindow().getDecorView().getRootWindowInsets();
        if (insets == null)
            return;
        final int sysTop = insets.getInsets (WindowInsets.Type.systemBars()).top;
        final int cutoutTop = insets.getInsets (WindowInsets.Type.displayCutout()).top;
        final int topPx = Math.max (sysTop, cutoutTop);
        final int navBottom = insets.getInsetsIgnoringVisibility (WindowInsets.Type.navigationBars()).bottom;
        final int sysBottom = insets.getInsets (WindowInsets.Type.systemBars()).bottom;
        final int bottomPx = Math.max (navBottom, sysBottom);
        if (topPx == lastSafeAreaTopPx && bottomPx == lastSafeAreaBottomPx)
            return;
        lastSafeAreaTopPx = topPx;
        lastSafeAreaBottomPx = bottomPx;
        final float density = getResources().getDisplayMetrics().density;
        Log.i (TAG, "safe area: top=" + topPx + "px (" + (topPx / density) + "dp), bottom=" + bottomPx
                    + "px (" + (bottomPx / density) + "dp)");
        onSafeAreaInsetsChanged (topPx, bottomPx, density);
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

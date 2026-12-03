package uk.steveveitch.gridcontroller;

import android.app.Notification;
import android.app.NotificationChannel;
import android.app.NotificationManager;
import android.app.PendingIntent;
import android.app.Service;
import android.content.Context;
import android.content.Intent;
import android.content.pm.ServiceInfo;
import android.os.IBinder;
import android.util.Log;

// Story 17 (CAP-14 / AD-25): the playback keep-alive foreground service.
//
// The engine lives in the process (AD-2), so screen-off playback survives as
// long as the process is not frozen. While the transport is playing the C++
// shell starts this service; when it stops, the shell stops the service. The
// service owns no audio and no state — it is the process-lifetime pin and the
// visible notification. A start refusal is logged and playback continues in
// the foreground only (AD-25's visible-failure posture).
//
// START_NOT_STICKY on purpose: a restarted service with no live session behind
// it would claim playback that does not exist; process death recovers from the
// last autosave (CAP-1) instead.
public class PlaybackService extends Service
{
    private static final String TAG = "GridController";
    private static final String CHANNEL_ID = "playback";
    private static final int NOTIFICATION_ID = 1001;

    @Override
    public void onCreate()
    {
        super.onCreate();
        final NotificationManager manager = getSystemService (NotificationManager.class);
        if (manager != null && manager.getNotificationChannel (CHANNEL_ID) == null)
            manager.createNotificationChannel (
                new NotificationChannel (CHANNEL_ID, "Playback", NotificationManager.IMPORTANCE_LOW));
    }

    @Override
    public int onStartCommand (Intent intent, int flags, int startId)
    {
        final PendingIntent content = PendingIntent.getActivity (
            this, 0, new Intent (this, MainActivity.class).setFlags (Intent.FLAG_ACTIVITY_SINGLE_TOP),
            PendingIntent.FLAG_IMMUTABLE);

        final Notification notification = new Notification.Builder (this, CHANNEL_ID)
            .setSmallIcon (android.R.drawable.ic_media_play)
            .setContentTitle ("Grid Controller")
            .setContentText ("Playback is running")
            .setContentIntent (content)
            .setOngoing (true)
            .build();

        try
        {
            startForeground (NOTIFICATION_ID, notification, ServiceInfo.FOREGROUND_SERVICE_TYPE_MEDIA_PLAYBACK);
            Log.i (TAG, "playback service: foreground (the process is pinned while the transport plays)");
        }
        catch (Exception e)
        {
            Log.i (TAG, "playback service: startForeground FAILED: " + e.getMessage()
                        + " (playback continues only while the app is foreground)");
        }
        return START_NOT_STICKY;
    }

    @Override
    public void onDestroy()
    {
        Log.i (TAG, "playback service: stopped (the transport is no longer playing)");
        super.onDestroy();
    }

    @Override
    public IBinder onBind (Intent intent)
    {
        return null;
    }

    //======================================================================
    // The shell's entry points (called from MainActivity's native bridge).
    //======================================================================
    static void start (Context context)
    {
        try
        {
            context.startForegroundService (new Intent (context, PlaybackService.class));
        }
        catch (Exception e)
        {
            Log.i (TAG, "playback service: could not start: " + e.getMessage());
        }
    }

    static void stop (Context context)
    {
        try
        {
            context.stopService (new Intent (context, PlaybackService.class));
        }
        catch (Exception e)
        {
            Log.i (TAG, "playback service: could not stop: " + e.getMessage());
        }
    }
}

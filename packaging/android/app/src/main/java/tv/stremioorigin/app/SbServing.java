package tv.stremioorigin.app;

import android.app.Notification;
import android.app.NotificationChannel;
import android.app.NotificationManager;
import android.app.PendingIntent;
import android.app.Service;
import android.content.Context;
import android.content.Intent;
import android.os.Build;
import android.os.Handler;
import android.os.IBinder;
import android.util.Log;

/** Keeps the app running in the back while another player plays a stream this app serves on 127.0.0.1 (a P2P film, one that
 *  needs its own request headers). Without it Android 14 freezes the app and closes its connections about 70 s after the
 *  hand-over, and the film stops once the other player's buffer is empty. From the hand-over until that player is done
 *  (MainActivity.onActivityResult), and never longer than the time Android allows such work. */
public final class SbServing extends Service {
    private static final String CHANNEL = "other-player";
    private static final int ID = 7322;
    private static final long LONGEST_MS = 6 * 60 * 60 * 1000L;   // (Android 15's own limit for this kind of service, a day)
    private static boolean wanted, running;   // (all of this on the main thread)
    private static String text = "";
    private Handler clock;

    // asked for with the app still in front: from the back Android refuses it
    static void hold(MainActivity a, String words) {
        text = words != null ? words : "";
        wanted = true;
        try {
            Intent i = new Intent(a, SbServing.class);
            if (Build.VERSION.SDK_INT >= 26) a.startForegroundService(i); else a.startService(i);
        } catch (IllegalStateException | SecurityException e) {
            Log.w(MainActivity.TAG, "the stream's service was refused: " + e.getClass().getSimpleName());
        }
    }
    static void done(Context c) {
        wanted = false;
        if (running) c.stopService(new Intent(c, SbServing.class));   // (one not in the foreground yet may not be stopped: it ends itself)
    }

    @Override public int onStartCommand(Intent intent, int flags, int startId) {
        try { startForeground(ID, notification()); }
        catch (IllegalStateException | SecurityException e) {   // (refused, or the day's time is used up: as without it)
            Log.w(MainActivity.TAG, "the stream's service was refused: " + e.getClass().getSimpleName());
            wanted = false;
        }
        if (!wanted || MainActivity.self == null) { stopSelf(); return START_NOT_STICKY; }
        running = true;
        if (clock == null) (clock = new Handler(getMainLooper())).postDelayed(this::stopSelf, LONGEST_MS);
        return START_NOT_STICKY;
    }
    // Android 15 says when the time is over; a service that goes on after that ends the app
    @Override public void onTimeout(int startId, int type) { stopSelf(); }
    @Override public IBinder onBind(Intent intent) { return null; }
    @Override public void onDestroy() {
        running = false;
        if (clock != null) clock.removeCallbacksAndMessages(null);
        super.onDestroy();
    }

    private Notification notification() {
        Notification.Builder b;
        if (Build.VERSION.SDK_INT >= 26) {
            getSystemService(NotificationManager.class).createNotificationChannel(
                new NotificationChannel(CHANNEL, text.isEmpty() ? "Origin" : text, NotificationManager.IMPORTANCE_LOW));
            b = new Notification.Builder(this, CHANNEL);
        } else {
            b = new Notification.Builder(this);
        }
        return b.setSmallIcon(android.R.drawable.stat_sys_upload).setContentTitle("Origin").setContentText(text)
            .setContentIntent(PendingIntent.getActivity(this, ID, new Intent(this, MainActivity.class),
                PendingIntent.FLAG_IMMUTABLE | PendingIntent.FLAG_UPDATE_CURRENT))
            .setOngoing(true).setOnlyAlertOnce(true).build();
    }
}

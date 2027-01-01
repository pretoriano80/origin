package tv.stremioorigin.app;

import android.Manifest;
import android.app.Activity;
import android.content.Intent;
import android.content.pm.PackageManager;
import android.net.Uri;
import android.os.Build;
import android.os.Environment;
import android.os.storage.StorageManager;
import android.os.storage.StorageVolume;
import android.provider.Settings;
import android.util.Log;

import java.io.File;
import java.nio.charset.StandardCharsets;

/* My files (src/core/localfiles.c): which storage this device has (its own, USB drives, cards), and the permission to
   read it. Android 11 and later: "All files access", a page of the system's settings; a TV without that page has the
   ordinary question for videos, which shows videos but not the subtitle files beside them. Before 11: the ordinary
   question is for everything. */
final class SbFiles {
    static final int ASK = 735;
    static final int NONE = 0, VIDEOS = 1, ALL = 2;   // (LF_ACCESS_*)
    private static boolean pageShown;

    private static String ordinary() {
        return Build.VERSION.SDK_INT >= 33 ? Manifest.permission.READ_MEDIA_VIDEO : Manifest.permission.READ_EXTERNAL_STORAGE;
    }
    static int access(Activity a) {
        if (Build.VERSION.SDK_INT >= 30 && Environment.isExternalStorageManager()) return ALL;
        if (a.checkSelfPermission(ordinary()) != PackageManager.PERMISSION_GRANTED) return NONE;
        return Build.VERSION.SDK_INT >= 30 ? VIDEOS : ALL;
    }
    private static File folder(StorageVolume v) {
        if (Build.VERSION.SDK_INT >= 30) return v.getDirectory();
        try { return new File((String) StorageVolume.class.getMethod("getPath").invoke(v)); }   // (public only since 11)
        catch (ReflectiveOperationException | RuntimeException e) { return null; }
    }
    /* the first byte is the access, then "<path>\t<name>\n" each */
    static byte[] places(Activity a) {
        StringBuilder b = new StringBuilder().append((char) ('0' + access(a)));
        StorageManager sm = a.getSystemService(StorageManager.class);
        boolean own = false;
        if (sm != null) for (StorageVolume v : sm.getStorageVolumes()) {
            String st = v.getState();
            if (!Environment.MEDIA_MOUNTED.equals(st) && !Environment.MEDIA_MOUNTED_READ_ONLY.equals(st)) continue;
            File f = folder(v);
            if (f == null) continue;
            if (v.isPrimary()) own = true;
            String n = v.isPrimary() ? "" : v.getDescription(a);   // (the device's own: named by the app)
            b.append(f.getPath()).append('\t').append(n == null ? f.getName() : n.replace('\n', ' ').replace('\t', ' ')).append('\n');
        }
        if (!own) b.append(Environment.getExternalStorageDirectory().getPath()).append("\t\n");
        return b.toString().getBytes(StandardCharsets.UTF_8);
    }
    private static boolean show(Activity a, String action, boolean ours) {
        Intent i = new Intent(action);
        if (ours) i.setData(Uri.fromParts("package", a.getPackageName(), null));
        try {
            android.content.pm.ResolveInfo r = a.getPackageManager().resolveActivity(i, 0);
            if (r != null && r.priority < 0) return false;   // (Android TV's own "no app can do this")
            a.startActivity(i);
            Log.i("Origin", "files: " + action);
            return true;
        } catch (RuntimeException e) { Log.w("Origin", "files: no page for " + action + ": " + e.getClass().getSimpleName()); return false; }
    }
    private static boolean allPage(Activity a) {
        return Build.VERSION.SDK_INT >= 30 && (show(a, Settings.ACTION_MANAGE_APP_ALL_FILES_ACCESS_PERMISSION, true)
                || show(a, Settings.ACTION_MANAGE_ALL_FILES_ACCESS_PERMISSION, false));
    }
    /* the next access up. The page for all files first; back from it without that, the ordinary question */
    static boolean ask(Activity a) {
        int have = access(a);
        if (have == ALL) return false;
        if (have == VIDEOS) return allPage(a) || show(a, Settings.ACTION_APPLICATION_DETAILS_SETTINGS, true);
        if (!pageShown && allPage(a)) { pageShown = true; return true; }
        pageShown = false;
        android.content.SharedPreferences p = a.getSharedPreferences("files", 0);
        if (p.getBoolean("asked", false) && !a.shouldShowRequestPermissionRationale(ordinary()))   // refused for good: the system asks no more
            return show(a, Settings.ACTION_APPLICATION_DETAILS_SETTINGS, true);
        p.edit().putBoolean("asked", true).apply();
        a.runOnUiThread(() -> a.requestPermissions(new String[] { ordinary() }, ASK));
        return true;
    }
}

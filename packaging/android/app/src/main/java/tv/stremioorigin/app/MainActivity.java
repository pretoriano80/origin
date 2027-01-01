package tv.stremioorigin.app;

import android.content.Context;
import android.content.Intent;
import android.content.pm.ActivityInfo;
import android.content.pm.PackageInfo;
import android.content.res.AssetManager;
import android.graphics.Color;
import android.graphics.Matrix;
import android.graphics.PixelFormat;
import android.media.MediaCodecInfo;
import android.media.MediaCodecList;
import android.net.wifi.WifiManager;
import android.os.Build;
import android.os.Bundle;
import android.system.Os;
import android.util.Log;
import android.view.Display;
import android.view.DisplayCutout;
import android.view.HapticFeedbackConstants;
import android.view.KeyCharacterMap;
import android.view.KeyEvent;
import android.view.InputDevice;
import android.view.MotionEvent;
import android.view.View;
import android.view.ViewGroup;
import android.view.WindowManager;
import android.window.OnBackInvokedDispatcher;
import android.widget.FrameLayout;
import android.widget.RelativeLayout;

import java.io.File;
import java.io.DataInputStream;
import java.io.FileInputStream;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.io.FileOutputStream;
import java.io.InputStream;
import java.io.OutputStream;
import java.util.Locale;

import org.libsdl.app.SDLActivity;
import org.libsdl.app.SDLSurface;
import org.libsdl.app.SbEdit;

/* SDL's activity, plus what the C side reads before it starts (environment variables, see
   src/platform/android/plat_android.c): the assets copied out of the APK, the data and library folders, the
   device and what its screen and decoders can do. The screen is a 16:9 box (Box) holding, bottom to top, the
   video (SbPlayer's SurfaceView in a clipping frame), its subtitles, and SDL's translucent surface. */
public class MainActivity extends SDLActivity {
    static final String TAG = "StremioOrigin";
    static MainActivity self;
    static Box box;
    /* a phone or a tablet (SB_FORM): the screen is the app's whole, it stands upright (a tablet turns freely), the
       system bars show while browsing and hide for a film; a TV keeps its 16:9 box and landscape */
    static boolean touch, tablet;
    static boolean resumed;   // in front: a TV player goes on behind Home, with no surface to show frames on
    static volatile int film;   /* the C side asked for a film's full screen */
    /* every variable set for the C side, also handed over by envList(): native code running under a translation layer
       (an ARM build on an x86 emulator) has its own copy of the environment, which Os.setenv does not reach */
    static final java.util.LinkedHashMap<String, String> env = new java.util.LinkedHashMap<>();
    static void setenv(String k, String v) throws Exception { Os.setenv(k, v, true); env.put(k, v); }
    public static String envList() { StringBuilder b = new StringBuilder(); for (java.util.Map.Entry<String, String> e : env.entrySet()) b.append(e.getKey()).append('=').append(e.getValue().replace('\n', ' ')).append('\n'); return b.toString(); }

    @Override protected String[] getLibraries() { return new String[] { "SDL2", "curl", "main" }; }

    @Override protected SDLSurface createSDLSurface(Context c) {
        return touch ? super.createSDLSurface(c) : new TvSurface(c);
    }

    /* A phone finds this TV by asking the whole network (src/core/cast.c). Many devices drop such packets on Wi-Fi unless
       an app holds this lock. For as long as the app runs, as the receiver does; not on a phone, where it costs battery */
    private static WifiManager.MulticastLock hearing;
    private void hearPhones() {
        try {
            WifiManager w = (WifiManager) getApplicationContext().getSystemService(Context.WIFI_SERVICE);
            if (w == null || hearing != null) return;
            hearing = w.createMulticastLock("origin-cast");
            hearing.setReferenceCounted(false);
            hearing.acquire();
        } catch (RuntimeException e) { Log.w(TAG, "phones may not find this TV on Wi-Fi", e); }
    }

    @Override protected void onCreate(Bundle saved) {
        self = this;
        prepareEnvironment(getIntent());
        pickDrawSize(this, getIntent()); // (before SDL makes its surface)
        super.onCreate(saved);
        if (mBrokenLibraries || mLayout == null) return;
        if (touch) {
            SbDownloads.opened(this);
            applyBrowse();
            setRequestedOrientation(browseOrientation());
        } else {
            getWindow().addFlags(WindowManager.LayoutParams.FLAG_FULLSCREEN);
            getWindow().getDecorView().setBackgroundColor(Color.BLACK);
            hearPhones();
        }
        // SDL's surface over the video: translucent, and on the media-overlay layer above the player's SurfaceView
        mSurface.getHolder().setFormat(PixelFormat.TRANSLUCENT);
        mSurface.setZOrderMediaOverlay(true);
        ViewGroup parent = (ViewGroup) mLayout.getParent(); if (parent != null) parent.removeView(mLayout);
        box = new Box(this);
        SbPlayer.attach(this, box);            // the video frame and the subtitle view, under SDL's layout
        SbSession.init();
        box.addView(mLayout, new FrameLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT));
        setContentView(box);
        SbEdit.install(this);                  // SDL's hidden text field, told each field's kind (uiKeyboardKind)
        /* Android 13+ (predictive back, on in the manifest): Back, the gesture or a remote's or the bar's key, comes here
           instead of as KEYCODE_BACK; it goes to the app as that key, so each page decides as before (Home's twice to
           leave included). Older versions still send the key */
        if (Build.VERSION.SDK_INT >= 33)
            getOnBackInvokedDispatcher().registerOnBackInvokedCallback(OnBackInvokedDispatcher.PRIORITY_DEFAULT, () -> {
                onNativeKeyDown(KeyEvent.KEYCODE_BACK);
                onNativeKeyUp(KeyEvent.KEYCODE_BACK);
            });
        if (newLink(saved, getIntent())) takeLink(getIntent());
        SbUpdater.goOn(this);
    }
    /* the intent the activity was made for is news only once. Android keeps it and hands it over again when it makes the
       activity anew (saved: the system had ended the app) and when the app is picked from the recent ones: a link of days
       ago is not what the viewer opened now. A new link then comes through onNewIntent */
    static boolean newLink(Bundle saved, Intent i) {
        return saved == null && i != null && (i.getFlags() & Intent.FLAG_ACTIVITY_LAUNCHED_FROM_HISTORY) == 0;
    }

    // Low-memory TVs (under 1200 MB, the same cut-off as the C-side tiers) draw the interface at 720p: it saves about
    // 4.6 MB per 32-bit buffer and costs some sharpness through the TV scaler. Whether that is what stops the 1 GB
    // sticks being killed is still unconfirmed (#47). It is no cure for slow frames on a 2 GB TV, where the cost was the
    // driver copying the vertex buffer, not the pixels (see SB_VTX_CLIENT_ARRAYS in target.h).
    // Video keeps its own full-size surface. The development launch option can still select a drawing size explicitly.
    static int maxW = 1920, maxH = 1080;
    static void pickDrawSize(Context c, Intent in) {
        String res = in != null ? in.getStringExtra("SB_RES") : null;
        long totalMb = 0;
        try {
            android.app.ActivityManager am = (android.app.ActivityManager) c.getSystemService(Context.ACTIVITY_SERVICE);
            android.app.ActivityManager.MemoryInfo mi = new android.app.ActivityManager.MemoryInfo();
            am.getMemoryInfo(mi);
            totalMb = mi.totalMem / (1024 * 1024);
        } catch (Exception e) { /* unknown: full size */ }
        String memOverride = env.get("SB_MEMMB"); // the same development override plat_mem_total_mb() honours
        if (memOverride != null) try { totalMb = Long.parseLong(memOverride.trim()); } catch (NumberFormatException e) { }
        boolean light = "720".equals(res) || (res == null && !touch && totalMb > 0 && totalMb < 1200);
        maxW = light ? 1280 : 1920;
        maxH = light ? 720 : 1080;
        Log.i("StremioOrigin", "drawing at most " + maxW + "x" + maxH + " (" + totalMb + " MB)");
    }

    static class TvSurface extends SDLSurface {
        int fixedW, fixedH;
        final Matrix inputScale = new Matrix();

        TvSurface(Context c) {
            super(c);
            // Keep the view at box size when the buffer is fixed.
            setLayoutParams(new RelativeLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT));
            View.OnGenericMotionListener motion = getMotionListener();
            setOnGenericMotionListener((v, e) -> {
                if (e.getActionMasked() != MotionEvent.ACTION_HOVER_MOVE || !e.isFromSource(InputDevice.SOURCE_MOUSE))
                    return motion.onGenericMotion(v, e);
                MotionEvent scaled = bufferEvent(e);
                try { return motion.onGenericMotion(v, scaled); }
                finally { if (scaled != e) scaled.recycle(); }
            });
        }

        @Override protected void onSizeChanged(int w, int h, int oldw, int oldh) {
            super.onSizeChanged(w, h, oldw, oldh);
            if (w <= 0 || h <= 0) return;
            double scale = Math.min((double) maxW / w, (double) maxH / h);
            int fw = scale < 1 ? Math.max(1, (int)Math.round(w * scale)) : 0;
            int fh = scale < 1 ? Math.max(1, (int)Math.round(h * scale)) : 0;
            if (fw == fixedW && fh == fixedH) return;
            fixedW = fw; fixedH = fh;
            if (fw > 0) getHolder().setFixedSize(fw, fh);
            else getHolder().setSizeFromLayout();
        }

        // SDL uses the buffer size for mouse pixels and for normalizing touches.
        MotionEvent bufferEvent(MotionEvent e) {
            int w = getWidth(), h = getHeight();
            if (w <= 0 || h <= 0 || !mIsSurfaceReady || (w == mWidth && h == mHeight)) return e;
            inputScale.setScale(mWidth / w, mHeight / h);
            MotionEvent scaled = MotionEvent.obtain(e);
            scaled.transform(inputScale);
            return scaled;
        }

        @Override public boolean onTouch(View v, MotionEvent e) {
            MotionEvent scaled = bufferEvent(e);
            try { return super.onTouch(v, scaled); }
            finally { if (scaled != e) scaled.recycle(); }
        }
    }

    /* a phone sent to the back (Home, another app, the screen off): whatever plays stops at once, the film or a card's
       preview (the app's own loop sleeps while it is away, so it is done here). In split screen or a free window
       (Android 7-9 pause the half not last touched) the app is still seen and SDL keeps drawing until onStop, so the
       film goes on, its watchdogs too, until onStop */
    @Override protected void onPause() {
        super.onPause();
        if (SbPip.entering()) { SbPip.changed(true); return; }   // the film goes on in the small window (until onStop: closed, or the screen locked)
        if (Build.VERSION.SDK_INT >= 24 && isInMultiWindowMode()) return;
        resumed = false; if (touch) SbPlayer.pause();
    }
    @Override protected void onStop() { super.onStop(); resumed = false; if (touch || SbPlayer.held()) SbPlayer.pause(); }
    /* the screen unlocked with the small window still up: it never has the focus SDL waits for before its thread goes on */
    @Override protected void onStart() { if (SbPip.on) { mHasFocus = true; resumed = true; } super.onStart(); }
    @Override protected void onUserLeaveHint() { super.onUserLeaveHint(); SbPip.leaving(); }
    @Override public void onPictureInPictureModeChanged(boolean on, android.content.res.Configuration c) { super.onPictureInPictureModeChanged(on, c); SbPip.changed(on); }
    /* SDL's surface keeps the full screen's size in the small window: SDL and the C side see no change */
    static void keepSurface(boolean on) {
        if (mSurface == null || box == null || box.fullW <= 0) return;
        if (on) mSurface.getHolder().setFixedSize(box.fullW, box.fullH); else mSurface.getHolder().setSizeFromLayout();
    }
    @Override protected void onResume() { super.onResume(); resumed = true; SbUpdater.onResume(this); if (touch && film == 1) applyFilm(true); }

    // ---- phones and tablets (src/platform/android/bridge_android.c calls these from the app's thread) ----
    static final int PAGE = 0xff0c0b11;   /* the app's page colour (app.h PAGE): the bars blend into it */
    int browseOrientation() { return tablet ? ActivityInfo.SCREEN_ORIENTATION_FULL_USER : ActivityInfo.SCREEN_ORIENTATION_USER_PORTRAIT; }
    /* SDL turns the screen as its window asks once it is made; on a phone or tablet the app decides instead */
    @Override public void setOrientationBis(int w, int h, boolean resizable, String hint) { if (!touch) super.setOrientationBis(w, h, resizable, hint); }
    @SuppressWarnings("deprecation")
    void applyBrowse() {
        getWindow().clearFlags(WindowManager.LayoutParams.FLAG_FULLSCREEN);
        getWindow().setStatusBarColor(PAGE);
        getWindow().setNavigationBarColor(PAGE);
        getWindow().getDecorView().setBackgroundColor(PAGE);
        WindowManager.LayoutParams lp = getWindow().getAttributes();
        if (Build.VERSION.SDK_INT >= 28)
            lp.layoutInDisplayCutoutMode = WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_SHORT_EDGES;
        getWindow().setAttributes(lp);
        if (Build.VERSION.SDK_INT >= 30)
            getWindow().setDecorFitsSystemWindows(false);
        getWindow().getDecorView().setSystemUiVisibility(View.SYSTEM_UI_FLAG_LAYOUT_STABLE |
            View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN | View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION);
    }
    void applyFilm(boolean on) {
        if (!on) { applyBrowse(); return; }
        View d = getWindow().getDecorView();
        WindowManager.LayoutParams lp = getWindow().getAttributes();
        if (on) {
            getWindow().addFlags(WindowManager.LayoutParams.FLAG_FULLSCREEN);
            if (Build.VERSION.SDK_INT >= 28) lp.layoutInDisplayCutoutMode = WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_SHORT_EDGES;
            d.setSystemUiVisibility(View.SYSTEM_UI_FLAG_FULLSCREEN | View.SYSTEM_UI_FLAG_HIDE_NAVIGATION | View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY
                | View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN | View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION | View.SYSTEM_UI_FLAG_LAYOUT_STABLE);
        }
        getWindow().setAttributes(lp);
    }
    public static void uiOrientation(final int landscape) {
        final MainActivity a = self; if (a == null || !touch) return;
        a.runOnUiThread(() -> a.setRequestedOrientation(landscape != 0 ? ActivityInfo.SCREEN_ORIENTATION_SENSOR_LANDSCAPE : a.browseOrientation()));
    }
    public static void uiImmersive(final int on) {
        final MainActivity a = self; if (a == null || !touch) return; film = on;
        a.runOnUiThread(() -> a.applyFilm(on != 0));
    }
    /* the field the system keyboard types next (plat.h KB_*), before SDL_StartTextInput or as it moves to another */
    public static void uiKeyboardKind(final int kind) {
        final MainActivity a = self; if (a == null) return;
        a.runOnUiThread(() -> SbEdit.setKind(a, kind));
    }
    /* kind (plat.h HAPTIC_*): 0 a long press, 1 a chip, tab or season tick, 2 a confirmation (CONFIRM is API 30+) */
    public static void uiHaptic(final int kind) {
        final MainActivity a = self; if (a == null || box == null) return;
        final int c = kind == 1 ? HapticFeedbackConstants.CLOCK_TICK
            : kind == 2 ? (Build.VERSION.SDK_INT >= 30 ? HapticFeedbackConstants.CONFIRM : HapticFeedbackConstants.VIRTUAL_KEY)
            : HapticFeedbackConstants.LONG_PRESS;
        a.runOnUiThread(() -> box.performHapticFeedback(c));
    }
    /* the room occupied by visible system bars and a camera cutout: "top,bottom,left,right" in window pixels. The C
       side converts these physical pixels to its dp layout units. */
    static String lastSafe = "0,0,0,0";
    public static String uiSafeArea() { if (!SbPip.on) lastSafe = safeArea(); return lastSafe; }   // (the small window has none: the full screen's are kept)
    static String safeArea() {
        Box b = box; if (b == null || Build.VERSION.SDK_INT < 23) return "0,0,0,0";
        android.view.WindowInsets wi = b.getRootWindowInsets(); if (wi == null) return "0,0,0,0";
        int top = 0, bottom = 0, left = 0, right = 0;
        if (Build.VERSION.SDK_INT >= 30) {
            android.graphics.Insets i = wi.getInsets(android.view.WindowInsets.Type.systemBars() |
                android.view.WindowInsets.Type.displayCutout());
            left = i.left; top = i.top; right = i.right; bottom = i.bottom;
        } else {
            top = wi.getSystemWindowInsetTop(); bottom = wi.getSystemWindowInsetBottom();
            left = wi.getSystemWindowInsetLeft(); right = wi.getSystemWindowInsetRight();
            if (Build.VERSION.SDK_INT >= 28) {
                DisplayCutout c = wi.getDisplayCutout();
                if (c != null) {
                    top = Math.max(top, c.getSafeInsetTop()); bottom = Math.max(bottom, c.getSafeInsetBottom());
                    left = Math.max(left, c.getSafeInsetLeft()); right = Math.max(right, c.getSafeInsetRight());
                }
            }
        }
        return top + "," + bottom + "," + left + "," + right;
    }
    /* brightness: this window's, -1 following the system. One pending value and one posted runnable: a drag never floods the UI thread */
    static final java.util.concurrent.atomic.AtomicInteger brightWant = new java.util.concurrent.atomic.AtomicInteger(-2), volWant = new java.util.concurrent.atomic.AtomicInteger(-2);
    static final java.util.concurrent.atomic.AtomicBoolean brightPosted = new java.util.concurrent.atomic.AtomicBoolean(), volPosted = new java.util.concurrent.atomic.AtomicBoolean();
    public static int uiBrightnessGet() {
        final MainActivity a = self; if (a == null) return -1;
        int w = brightWant.get(); if (w >= 0) return w;
        float b = a.getWindow().getAttributes().screenBrightness;
        if (b >= 0) return Math.round(b * 100);
        try { return Math.round(android.provider.Settings.System.getInt(a.getContentResolver(), android.provider.Settings.System.SCREEN_BRIGHTNESS) * 100f / 255f); }
        catch (Exception e) { return -1; }
    }
    public static void uiBrightnessSet(final int pct) {
        final MainActivity a = self; if (a == null) return;
        brightWant.set(pct < 0 ? -1 : Math.min(100, pct));
        postBrightness(a);
    }
    /* one runnable at a time; a value that arrives while it applies one is posted again after it, never lost */
    static void postBrightness(final MainActivity a) {
        if (!brightPosted.compareAndSet(false, true)) return;
        a.runOnUiThread(() -> {
            int v = brightWant.get();
            if (v != -2) {
                WindowManager.LayoutParams lp = a.getWindow().getAttributes();
                lp.screenBrightness = v < 0 ? WindowManager.LayoutParams.BRIGHTNESS_OVERRIDE_NONE : Math.max(0.01f, Math.min(1f, v / 100f));
                a.getWindow().setAttributes(lp);
                brightWant.compareAndSet(v, -2);   // applied (unless a newer one came meanwhile): read the window again from now on
            }
            brightPosted.set(false);
            if (brightWant.get() != -2) postBrightness(a);
        });
    }
    static android.media.AudioManager audio(MainActivity a) { return (android.media.AudioManager) a.getSystemService(Context.AUDIO_SERVICE); }
    public static int uiVolumeGet() {
        final MainActivity a = self; if (a == null) return -1;
        int w = volWant.get(); if (w >= 0) return w;
        android.media.AudioManager am = audio(a); if (am == null) return -1;
        int max = am.getStreamMaxVolume(android.media.AudioManager.STREAM_MUSIC);
        return max > 0 ? Math.round(am.getStreamVolume(android.media.AudioManager.STREAM_MUSIC) * 100f / max) : -1;
    }
    /* 1 done, 0 unsupported, -2 a fixed-volume route */
    public static int uiVolumeSet(final int pct) {
        final MainActivity a = self; if (a == null) return 0;
        final android.media.AudioManager am = audio(a); if (am == null) return 0;
        if (am.isVolumeFixed()) return -2;
        volWant.set(Math.max(0, Math.min(100, pct)));
        postVolume(a, am);
        return 1;
    }
    static void postVolume(final MainActivity a, final android.media.AudioManager am) {
        if (!volPosted.compareAndSet(false, true)) return;
        a.runOnUiThread(() -> {
            int v = volWant.get();
            if (v >= 0) {
                int max = am.getStreamMaxVolume(android.media.AudioManager.STREAM_MUSIC);
                try { am.setStreamVolume(android.media.AudioManager.STREAM_MUSIC, Math.round(v * max / 100f), 0); } catch (SecurityException e) { Log.w(TAG, "volume", e); }
                volWant.compareAndSet(v, -2);   // applied (unless a newer one came meanwhile): the system's own level from now on
            }
            volPosted.set(false);
            if (volWant.get() != -2) postVolume(a, am);
        });
    }
    /* the system's gesture edges in window pixels: "left,top,right,bottom" */
    public static String uiGestureInsets() {
        Box b = box; if (b == null || Build.VERSION.SDK_INT < 29) return "0,0,0,0";
        android.view.WindowInsets wi = b.getRootWindowInsets(); if (wi == null) return "0,0,0,0";
        android.graphics.Insets g = wi.getSystemGestureInsets();
        return g.left + "," + g.top + "," + g.right + "," + g.bottom;
    }
    /* the system's font size (Settings > Display > Font size) in percent, for plat_text_scale: a phone's pages grow with
       it. The activity keeps running through a change (configChanges has fontScale), so its configuration is the new one */
    public static int uiFontScale() {
        MainActivity a = self; if (a == null) return 100;
        return Math.round(a.getResources().getConfiguration().fontScale * 100);
    }
    /* pixels per dp now, in thousandths, for plat_density: Settings > Display > Display size changes it under the app */
    public static int uiDensity() {
        MainActivity a = self; if (a == null) return 0;
        return Math.round(a.getResources().getDisplayMetrics().density * 1000);
    }
    /* a screen reader (TalkBack: a service that speaks) is on, and the words it is to read out (core/a11y.c) */
    public static int uiScreenReader() {
        MainActivity a = self; if (a == null) return 0;
        android.view.accessibility.AccessibilityManager m =
            (android.view.accessibility.AccessibilityManager) a.getSystemService(ACCESSIBILITY_SERVICE);
        return m != null && m.isEnabled() && !m.getEnabledAccessibilityServiceList(
            android.accessibilityservice.AccessibilityServiceInfo.FEEDBACK_SPOKEN).isEmpty() ? 1 : 0;
    }
    @SuppressWarnings("deprecation")
    public static void uiAnnounce(final byte[] b) {
        final MainActivity a = self; if (a == null || b == null) return;
        /* the C side's UTF-8, decoded here: a bad or cut byte becomes a replacement character instead of a JNI abort */
        final String s = new String(b, java.nio.charset.StandardCharsets.UTF_8);
        a.runOnUiThread(() -> a.getWindow().getDecorView().announceForAccessibility(s));
    }
    /* SDL's Java turns ACTION_CANCEL into ordinary lifts: the C side is told first, so a cancel acts on nothing */
    static native void nativeTouchCancel();
    @Override public boolean dispatchTouchEvent(android.view.MotionEvent e) {
        if (e.getActionMasked() == android.view.MotionEvent.ACTION_CANCEL) nativeTouchCancel();
        return super.dispatchTouchEvent(e);
    }
    /* only web pages and stremio:// links (an add-on's hand-off to the Stremio app); the scheme is normalised first,
       because Android matches intents on it case by case */
    public static boolean uiOpenUrl(String url) {
        final MainActivity a = self; if (a == null || url == null) return false;
        final android.net.Uri u = android.net.Uri.parse(url).normalizeScheme();
        final String sc = u.getScheme();
        if (!"https".equals(sc) && !"http".equals(sc) && !"stremio".equals(sc)) { Log.w(TAG, "open: scheme refused"); return false; }
        try {
            Intent i = new Intent(Intent.ACTION_VIEW, u); i.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
            final android.content.pm.ResolveInfo r = a.getPackageManager().resolveActivity(i, 0);
            if (r != null && r.priority < 0) return false;   // (Android TV's own "no app can do this")
            a.startActivity(i); return true;
        }
        catch (Exception e) { Log.w(TAG, "open " + u.getHost() + ": " + e.getClass().getSimpleName()); return false; }
    }
    /* My files (SbFiles): called from the native code, places() from a worker of its own */
    public static byte[] uiFilesPlaces() { final MainActivity a = self; return a == null ? null : SbFiles.places(a); }
    public static boolean uiFilesAsk() { final MainActivity a = self; return a != null && SbFiles.ask(a); }
    /* Settings > Playback > Player "Another app" (#507): the stream to a video player the user picks each time, with
       its name and the place to begin at in the extras those players read (MX Player, Just Player and Nova "title" and
       "position", Vimu "forcename" and "startfrom"), asked to hand back where it stopped (onActivityResult). false
       when no other app here plays videos (the manifest's <queries> lets them be seen) */
    static final int EXTERNAL_PLAY = 0x5b07;
    static native void nativeExternalDone(long posMs, long durMs, boolean ended);
    public static boolean uiPlayExternal(String url, String title, int posMs, String serving) {
        final MainActivity a = self; if (a == null || url == null) return false;
        final Intent i = new Intent(Intent.ACTION_VIEW);
        i.setDataAndType(android.net.Uri.parse(url), "video/*");
        boolean other = false;
        for (android.content.pm.ResolveInfo r : a.getPackageManager().queryIntentActivities(i, 0))
            if (r.activityInfo != null && r.priority >= 0 && !a.getPackageName().equals(r.activityInfo.packageName)) other = true;   // (below 0: Android TV's own "no app can do this")
        if (!other) return false;
        if (title != null && !title.isEmpty()) { i.putExtra("title", title); i.putExtra("forcename", title); }
        if (posMs > 0) { i.putExtra("position", posMs); i.putExtra("startfrom", posMs); }
        i.putExtra("return_result", true);
        a.runOnUiThread(() -> {
            if ("127.0.0.1".equals(android.net.Uri.parse(url).getHost())) SbServing.hold(a, serving);   // (this app's own server: it must go on running)
            try { a.startActivityForResult(Intent.createChooser(i, null), EXTERNAL_PLAY); }
            catch (Exception e) { SbServing.done(a); Log.w(TAG, "external player: " + e.getClass().getSimpleName()); nativeExternalDone(-1, -1, false); }
        });
        return true;
    }
    /* how the other player ended: MX Player and Just Player say "position", "duration" and "end_by", VLC "extra_position"
       and "extra_duration" (milliseconds, an int or a long); a player that says nothing hands back no place */
    @Override protected void onActivityResult(int req, int res, Intent data) {
        super.onActivityResult(req, res, data);
        if (req != EXTERNAL_PLAY) return;
        SbServing.done(this);
        long pos = -1, dur = -1; Object end = null;
        try {
            Bundle b = data != null ? data.getExtras() : null;
            pos = millis(b, "position", millis(b, "extra_position", -1)); dur = millis(b, "duration", millis(b, "extra_duration", -1));
            end = extra(b, "end_by");
        } catch (RuntimeException e) { Log.w(TAG, "external player's answer", e); }   // (an extra of a class only that app has)
        Log.i(TAG, "external player done (" + res + "): " + pos + " of " + dur + " ms, " + end);
        try { nativeExternalDone(pos, dur, "playback_completion".equals(end)); } catch (UnsatisfiedLinkError e) { /* the native library is not loaded */ }
    }
    @SuppressWarnings("deprecation")
    static Object extra(Bundle b, String k) { return b != null ? b.get(k) : null; }
    static long millis(Bundle b, String k, long d) { Object o = extra(b, k); return o instanceof Number ? ((Number) o).longValue() : d; }
    public static boolean uiDownloadNetwork(boolean wifiOnly) {
        MainActivity a = self;
        if (a == null || !touch) return false;
        android.net.ConnectivityManager cm = a.getSystemService(android.net.ConnectivityManager.class);
        android.net.Network network = cm == null ? null : cm.getActiveNetwork();
        android.net.NetworkCapabilities caps = network == null ? null : cm.getNetworkCapabilities(network);
        return caps != null && caps.hasCapability(android.net.NetworkCapabilities.NET_CAPABILITY_INTERNET)
                && (!wifiOnly || caps.hasTransport(android.net.NetworkCapabilities.TRANSPORT_WIFI));
    }
    /* whether the internet comes over the phone's own data now (a VPN over it says so too) */
    public static boolean uiMobileData() {
        MainActivity a = self;
        if (a == null) return false;
        android.net.ConnectivityManager cm = a.getSystemService(android.net.ConnectivityManager.class);
        android.net.Network network = cm == null ? null : cm.getActiveNetwork();
        android.net.NetworkCapabilities caps = network == null ? null : cm.getNetworkCapabilities(network);
        return caps != null && caps.hasTransport(android.net.NetworkCapabilities.TRANSPORT_CELLULAR)
                && !caps.hasTransport(android.net.NetworkCapabilities.TRANSPORT_WIFI);
    }
    public static void uiDownloadWords(byte[] lines) {
        SbDownloads.words(new String(lines, java.nio.charset.StandardCharsets.UTF_8));
    }
    public static boolean uiDownloadStatus(int progress, boolean visible) {
        MainActivity a = self;
        return a != null && touch && SbDownloads.update(a, progress, visible);
    }
    /* SDL's onDestroy waits for the C main() to return (its store is saved by then) but leaves the process alive, and
       the next launch would run main() again over the last run's C globals ("quitting" still set: the app closed on its
       first frame, issue #1). So the process ends here, and every launch starts a fresh one. */
    @Override protected void onDestroy() {
        SbSession.release();
        SbPlayer.release();
        boolean left = SbDownloads.left();
        super.onDestroy();
        if (left) SbDownloads.stopped(this);
        Log.i(TAG, "activity gone: ending the process");
        android.os.Process.killProcess(android.os.Process.myPid());
    }
    @Override protected void onNewIntent(Intent i) { super.onNewIntent(i); setIntent(i); takeLink(i); }
    /* an origin://detail/<type>/<id> link the app was opened with (a browser, another app): the C side opens the title
       once it can (app_link); only that scheme, as the manifest asks for */
    static native void nativeLink(String url);
    static void takeLink(Intent i) {
        SbShortcuts.take(i);
        android.net.Uri u = i != null && Intent.ACTION_VIEW.equals(i.getAction()) ? i.getData() : null;
        if (u == null || !"origin".equalsIgnoreCase(u.getScheme())) return;
        try { nativeLink(u.toString()); } catch (UnsatisfiedLinkError e) { /* the native library is not loaded */ }
    }

    /* the system asking apps to let go of memory: while the app is in front (running low or critical) or in the back and
       first in line to be ended; the C side lets its pictures go (plat_mem_warning). SDL already forwards onLowMemory */
    static native void nativeTrimMemory(int level);
    @SuppressWarnings("deprecation")
    @Override public void onTrimMemory(int level) {
        super.onTrimMemory(level);
        if (level == TRIM_MEMORY_RUNNING_LOW || level == TRIM_MEMORY_RUNNING_CRITICAL || level >= TRIM_MEMORY_BACKGROUND) {
            Log.i(TAG, "trim memory " + level);
            try { nativeTrimMemory(level); } catch (UnsatisfiedLinkError e) { /* the native library is not loaded */ }
        }
    }

    boolean hookOurs;   // the headphones' button went down with a film open: its release is the film's too
    /* the remote's keys SDL has no name for, as keys it does (plat_map_key reads them back); every key as a
       keyboard's, so a remote that calls itself a gamepad still sends keys and not joystick buttons */
    @Override public boolean dispatchKeyEvent(KeyEvent e) {
        int k = e.getKeyCode(), m = k;
        switch (k) {
            case KeyEvent.KEYCODE_PROG_RED: m = KeyEvent.KEYCODE_F1; break;
            case KeyEvent.KEYCODE_PROG_GREEN: m = KeyEvent.KEYCODE_F2; break;
            case KeyEvent.KEYCODE_PROG_YELLOW: m = KeyEvent.KEYCODE_F3; break;
            case KeyEvent.KEYCODE_PROG_BLUE: m = KeyEvent.KEYCODE_F4; break;
            case KeyEvent.KEYCODE_CHANNEL_UP: m = KeyEvent.KEYCODE_PAGE_UP; break;
            case KeyEvent.KEYCODE_CHANNEL_DOWN: m = KeyEvent.KEYCODE_PAGE_DOWN; break;
            case KeyEvent.KEYCODE_MEDIA_PLAY: m = KeyEvent.KEYCODE_MEDIA_EJECT; break;   // SDL has no name for Play: Eject (no remote has it) carries it, plat_map_key reads it as K_PLAY, so a Play key never pauses
            case KeyEvent.KEYCODE_MEDIA_PAUSE: m = KeyEvent.KEYCODE_BREAK; break;
            // skip keys of some remotes, and the button on wired headphones: SDL knows neither, and takes them all the same. That
            // button pauses the film; with none open it is left to the system, for the app that plays music behind this one
            case KeyEvent.KEYCODE_MEDIA_SKIP_FORWARD: case KeyEvent.KEYCODE_MEDIA_STEP_FORWARD: m = KeyEvent.KEYCODE_MEDIA_FAST_FORWARD; break;
            case KeyEvent.KEYCODE_MEDIA_SKIP_BACKWARD: case KeyEvent.KEYCODE_MEDIA_STEP_BACKWARD: m = KeyEvent.KEYCODE_MEDIA_REWIND; break;
            case KeyEvent.KEYCODE_HEADSETHOOK:
                if (e.getAction() == KeyEvent.ACTION_DOWN && e.getRepeatCount() == 0) hookOurs = SbSession.session != null && SbSession.session.isActive();
                if (!hookOurs) return false;
                m = KeyEvent.KEYCODE_MEDIA_PLAY_PAUSE; break;
            case KeyEvent.KEYCODE_BUTTON_A: m = KeyEvent.KEYCODE_DPAD_CENTER; break;
            case KeyEvent.KEYCODE_BUTTON_B: m = KeyEvent.KEYCODE_BACK; break;
            default: break;
        }
        int src = e.getSource();
        boolean pad = (src & InputDevice.SOURCE_GAMEPAD) == InputDevice.SOURCE_GAMEPAD || (src & InputDevice.SOURCE_JOYSTICK) == InputDevice.SOURCE_JOYSTICK;
        if (m != k || pad)
            e = new KeyEvent(e.getDownTime(), e.getEventTime(), e.getAction(), m, e.getRepeatCount(), e.getMetaState(), e.getDeviceId(), e.getScanCode(), e.getFlags(), InputDevice.SOURCE_KEYBOARD);
        if (!touch && !pad && e.getAction() == KeyEvent.ACTION_DOWN && isTextInputEvent(e))
            typed(e);
        return super.dispatchKeyEvent(e);
    }

    /* A letter of a real keyboard on a TV. SDL drops text while no field has the system's keyboard, so Search never got
       it: the native side takes it then (and leaves it to SDL while a field has that keyboard). An accent key waits for
       its letter. */
    static native void nativeTyped(String text, boolean letters);
    private int accent;
    private void typed(KeyEvent e) {
        int c = e.getUnicodeChar();
        if ((c & KeyCharacterMap.COMBINING_ACCENT) != 0) { accent = c & KeyCharacterMap.COMBINING_ACCENT_MASK; return; }
        if (accent != 0 && c != 0) {
            int both = KeyCharacterMap.getDeadChar(accent, c);
            if (both != 0) c = both;
            accent = 0;
        }
        if (c < ' ' || c == 127) return;
        InputDevice d = e.getDevice(); // (a remote may have digits; one with letters too is a keyboard)
        boolean letters = d != null && d.getKeyboardType() == InputDevice.KEYBOARD_TYPE_ALPHABETIC;
        try { nativeTyped(new String(Character.toChars(c)), letters); } catch (UnsatisfiedLinkError x) { /* the native library is not loaded */ }
    }

    static String exitReason(int r) {
        switch (r) {
            case 1: return "EXIT_SELF"; case 2: return "SIGNALED"; case 3: return "LOW_MEMORY"; case 4: return "CRASH";
            case 5: return "CRASH_NATIVE"; case 6: return "ANR"; case 7: return "INITIALIZATION_FAILURE"; case 8: return "PERMISSION_CHANGE";
            case 9: return "EXCESSIVE_RESOURCE_USAGE"; case 10: return "USER_REQUESTED"; case 11: return "USER_STOPPED";
            case 12: return "DEPENDENCY_DIED"; case 13: return "OTHER"; case 14: return "FREEZER"; case 15: return "PACKAGE_STATE_CHANGE";
            case 16: return "PACKAGE_UPDATED"; default: return "UNKNOWN";
        }
    }
    /* how the last process ended, for the log the user shares (plat_pre_init prints it): the system's record (API 30+: a Java crash,
       a native crash, an ANR, the system ending the app for memory, or a signal) and, from every Java crash, the exception and the
       memory it happened in (written by crashNote below), which tells a Java out-of-memory from a native crash */
    void noteLastExit() {
        env.remove("SB_ANDROID_LAST_EXIT"); env.remove("SB_ANDROID_LAST_CRASH"); env.remove("SB_ANDROID_LAST_TRACE");
        try {
            File f = new File(getFilesDir(), "last-crash.txt");
            if (f.exists()) {
                try (InputStream in = new FileInputStream(f)) {
                    byte[] note = new byte[600];
                    int length = in.read(note);
                    if (length > 0) {
                        String text = new String(note, 0, length, java.nio.charset.StandardCharsets.UTF_8);
                        setenv("SB_ANDROID_LAST_CRASH", text.replace('\n', ' ').replace('\r', ' '));
                    }
                }
                f.delete();
            }
        } catch (Exception e) { Log.d(TAG, "Previous crash note unavailable"); }
        if (android.os.Build.VERSION.SDK_INT < 30) return;
        try {
            android.app.ActivityManager am = getSystemService(android.app.ActivityManager.class);
            java.util.List<android.app.ApplicationExitInfo> records = am.getHistoricalProcessExitReasons(null, 0, 1);
            if (records.isEmpty()) return;
            android.app.ApplicationExitInfo info = records.get(0);
            setenv("SB_ANDROID_LAST_EXIT", ("reason=" + info.getReason() + "(" + exitReason(info.getReason()) + ") status=" + info.getStatus()
                + " importance=" + info.getImportance() + " rssKb=" + info.getRss() + " at=" + info.getTimestamp()
                + " desc=" + info.getDescription()).replace('\n', ' '));
            keepTrace(info);
        } catch (Exception e) {
            Log.d("StremioOrigin", "Previous process exit information unavailable");
        }
    }
    /* the system's own record of that end, for src/platform/android/crashrec.c: a native crash with its abort message and the
       functions it was in (Android 12+), or the threads of an app that did not respond. Kept few and not for long, so it can be missing */
    private void keepTrace(android.app.ApplicationExitInfo info) {
        int why = info.getReason();
        boolean anr = why == android.app.ApplicationExitInfo.REASON_ANR;
        if (!anr && (why != android.app.ApplicationExitInfo.REASON_CRASH_NATIVE || Build.VERSION.SDK_INT < 31)) return;
        File f = new File(getFilesDir(), "last-trace.bin");
        try (InputStream in = info.getTraceInputStream()) {
            if (in == null) return;
            try (OutputStream o = new FileOutputStream(f)) {
                byte[] b = new byte[65536];
                int n, left = anr ? 1 << 20 : 8 << 20;   // (a cut record still gives its first part)
                while (left > 0 && (n = in.read(b, 0, Math.min(b.length, left))) > 0) { o.write(b, 0, n); left -= n; }
            }
            setenv("SB_ANDROID_LAST_TRACE", (anr ? "anr:" : "native:") + f.getAbsolutePath());
        } catch (Exception e) { Log.d(TAG, "The system's record of the previous end is unavailable"); }
    }
    /* a Java crash leaves one line behind (the exception type and the memory) for the next start; then the system's own handler
       goes on as before (the app ends). Written by the crashing thread, so it does no more than it must */
    private static boolean crashNoteInstalled;
    static synchronized void crashNote(File filesDir) {
        if (crashNoteInstalled) return;
        final File f = new File(filesDir, "last-crash.txt");
        final Thread.UncaughtExceptionHandler prev = Thread.getDefaultUncaughtExceptionHandler();
        if (prev == null) return;
        Thread.setDefaultUncaughtExceptionHandler((th, ex) -> {
            try {
                Runtime rt = Runtime.getRuntime();
                String line = "exception=" + ex.getClass().getName() + " heap=" + (rt.totalMemory() - rt.freeMemory()) / 1048576 + "/" + rt.maxMemory() / 1048576
                    + "MB native=" + android.os.Debug.getNativeHeapAllocatedSize() / 1048576 + "MB at=" + System.currentTimeMillis();
                try (OutputStream o = new FileOutputStream(f)) { o.write(line.getBytes("UTF-8")); }
            } catch (Throwable ignored) { }
            prev.uncaughtException(th, ex);
        });
        crashNoteInstalled = true;
    }

    // ---- before SDL starts ----
    void prepareEnvironment(Intent intent) {
        try {
            File app = new File(getFilesDir(), "app"), data = new File(getFilesDir(), "data");
            data.mkdirs();
            copyAssetsIfNew(app);
            setenv("SB_ASSETS", new File(app, "assets").getAbsolutePath());
            setenv("SB_DATA", data.getAbsolutePath());
            setenv("SB_LIBDIR", getApplicationInfo().nativeLibraryDir);
            setenv("SB_DEVICE", deviceName());
            noteLastExit();
            crashNote(getFilesDir());
            Locale l = getResources().getConfiguration().getLocales().get(0);
            setenv("SB_LOCALE", l.getLanguage() + (l.getCountry().isEmpty() ? "" : "-" + l.getCountry()));
            setenv("SB_CLOCK24", android.text.format.DateFormat.is24HourFormat(this) ? "1" : "0");
            setenv("SB_VSYNC", "1");          // Android's buffer queue paces frames to the display
            setenv("TMPDIR", getCacheDir().getAbsolutePath());
            setenv("SB_TVCAPS", Caps.describe(this));
            setenv("SB_TV", isTv() ? "1" : "0");
            // the red and green keys on some remote or keyboard (Sony, Philips, TCL remotes have them; Google TV and Fire TV ones don't):
            // the guide names them only then
            boolean[] ck = android.view.KeyCharacterMap.deviceHasKeys(new int[] { KeyEvent.KEYCODE_PROG_RED, KeyEvent.KEYCODE_PROG_GREEN });
            setenv("SB_COLORKEYS", ck[0] && ck[1] ? "1" : "0");
            // phone, tablet or TV: a TV has the leanback feature, or no touch screen at all (a box with a remote)
            boolean tv = isTv() || !getPackageManager().hasSystemFeature("android.hardware.touchscreen");
            int sw = getResources().getConfiguration().smallestScreenWidthDp;
            setenv("SB_FORM", tv ? "tv" : sw >= 600 ? "tablet" : "phone");
            setenv("SB_DENSITY", String.valueOf(getResources().getDisplayMetrics().density));
            if (BuildConfig.DEV_HOOKS && intent != null && intent.getExtras() != null) {   // dev builds: SB_* from the launch (the tests)
                Bundle b = intent.getExtras();
                for (String k : b.keySet()) if (k.startsWith("SB_") || k.equals("LANG")) { Object v = b.get(k); if (v != null) { setenv(k, v.toString()); Log.i(TAG, "dev env " + k + "=" + v); } }
            }
            String f = env.get("SB_FORM"); touch = "phone".equals(f) || "tablet".equals(f); tablet = "tablet".equals(f);
            Log.i(TAG, "form " + f + " (smallest width " + sw + " dp)");
        } catch (Exception ex) { Log.e(TAG, "environment", ex); }
    }
    boolean isTv() { return getPackageManager().hasSystemFeature("android.software.leanback"); }
    static String deviceName() {
        String m = Build.MANUFACTURER + " " + Build.MODEL;
        return (self != null && self.isTv() ? "Android TV " : "Android ") + Build.VERSION.RELEASE + " " + m.trim();
    }
    /* the assets ship inside the APK under app/; the C side reads plain files, so they are copied out once per install */
    void copyAssetsIfNew(File dst) throws Exception {
        PackageInfo pi = getPackageManager().getPackageInfo(getPackageName(), 0);
        String stamp = pi.versionCode + ":" + pi.lastUpdateTime;
        File st = new File(dst, ".stamp");
        byte[] expected = stamp.getBytes(StandardCharsets.UTF_8);
        if (st.length() == expected.length) {
            try (DataInputStream in = new DataInputStream(new FileInputStream(st))) {
                byte[] actual = new byte[expected.length];
                in.readFully(actual);
                if (java.util.Arrays.equals(actual, expected)) return;
            } catch (IOException ignored) { /* incomplete install, refresh the assets */ }
        }
        long t0 = System.currentTimeMillis();
        deleteTree(dst); dst.mkdirs();
        int n = copyTree(getAssets(), "app", dst, new byte[65536]);
        try (OutputStream o = new FileOutputStream(st)) { o.write(expected); }
        Log.i(TAG, "assets: " + n + " files copied in " + (System.currentTimeMillis() - t0) + " ms");
    }
    static int copyTree(AssetManager am, String path, File dst, byte[] buf) throws Exception {
        String[] kids = am.list(path); int n = 0;
        if (kids == null || kids.length == 0) {
            dst.getParentFile().mkdirs();
            try (InputStream in = am.open(path); OutputStream out = new FileOutputStream(dst)) {
                int r;
                while ((r = in.read(buf)) != -1) out.write(buf, 0, r);
            }
            return 1;
        }
        dst.mkdirs();
        for (String k : kids) n += copyTree(am, path + "/" + k, new File(dst, k), buf);
        return n;
    }
    static void deleteTree(File f) { File[] k = f.listFiles(); if (k != null) for (File c : k) deleteTree(c); f.delete(); }

    /* a 16:9 box in the middle of the screen: every child is laid out in it (a wider screen gets black bars); a phone
       or a tablet: the whole screen */
    static class Box extends FrameLayout {
        int bx, by, bw, bh, fullW, fullH;   // full: the size on the whole screen, kept in the small window
        Box(Context c) { super(c); setBackgroundColor(touch ? PAGE : Color.BLACK); setClipChildren(true); }
        @Override protected void onMeasure(int ws, int hs) {
            int w = MeasureSpec.getSize(ws), h = MeasureSpec.getSize(hs);
            bw = w; bh = w * 9 / 16; if (bh > h) { bh = h; bw = h * 16 / 9; }
            if (touch) { bw = w; bh = h; }
            bx = (w - bw) / 2; by = (h - bh) / 2;
            if (!SbPip.on) { fullW = bw; fullH = bh; }
            else if (fullW > 0 && fullH > 0) {   // Picture in Picture: all of it, at the scale at which the film's part fills the window
                float vw = SbPip.view.width() * fullW, vh = SbPip.view.height() * fullH, s = Math.min(w / vw, h / vh);
                bw = Math.round(fullW * s); bh = Math.round(fullH * s);
                bx = Math.round((w - vw * s) / 2 - SbPip.view.left * bw); by = Math.round((h - vh * s) / 2 - SbPip.view.top * bh);
            }
            setMeasuredDimension(w, h);
            for (int i = 0; i < getChildCount(); i++) getChildAt(i).measure(MeasureSpec.makeMeasureSpec(bw, MeasureSpec.EXACTLY), MeasureSpec.makeMeasureSpec(bh, MeasureSpec.EXACTLY));
        }
        @Override protected void onLayout(boolean changed, int l, int t, int r, int b) {
            for (int i = 0; i < getChildCount(); i++) getChildAt(i).layout(bx, by, bx + bw, by + bh);
        }
    }

    /* what the screen and the decoders take, as the C side's SB_TVCAPS ("maxRes=2160,hdr=1,dv=0,av1=1,dts=0,truehd=0").
       The scan of every decoder (MediaCodecList) is slow on a TV box and ran on the main thread at each start: its answer only
       changes with the system build, so it is kept (SharedPreferences, keyed by Build.FINGERPRINT). The screen's modes and HDR
       types and what an HDMI receiver takes (AudioCapabilities) are read live: they change with the cable and the TV */
    static class Caps {
        static final class Scan { boolean dec4k, av1, dts, truehd, ac3, eac3, dvCodec; }
        static Scan scan() {
            Scan r = new Scan();
            for (MediaCodecInfo ci : new MediaCodecList(MediaCodecList.REGULAR_CODECS).getCodecInfos()) {
                if (ci.isEncoder()) continue;
                boolean hw = Build.VERSION.SDK_INT >= 29 ? ci.isHardwareAccelerated() : !(ci.getName().startsWith("OMX.google") || ci.getName().startsWith("c2.android"));
                // 4K counts only for a hardware decoder: Android's own software ones (c2.android.*) report 4K sizes as supported,
                // and a 4K film on them plays as a slide show
                if (hw) for (String t : ci.getSupportedTypes()) if (t.equalsIgnoreCase("video/hevc") || t.equalsIgnoreCase("video/avc")) {
                    try { MediaCodecInfo.VideoCapabilities vc = ci.getCapabilitiesForType(t).getVideoCapabilities(); if (vc != null && vc.isSizeSupported(3840, 2160)) r.dec4k = true; } catch (Exception ignored) {} }
                for (String t : ci.getSupportedTypes()) {
                    if (t.equalsIgnoreCase("video/av01") && hw) r.av1 = true;
                    if (t.equalsIgnoreCase("audio/vnd.dts") || t.equalsIgnoreCase("audio/vnd.dts.hd")) r.dts = true;
                    if (t.equalsIgnoreCase("audio/true-hd")) r.truehd = true;
                    if (t.equalsIgnoreCase("audio/ac3")) r.ac3 = true;
                    if (t.equalsIgnoreCase("audio/eac3") || t.equalsIgnoreCase("audio/eac3-joc")) r.eac3 = true;
                    if (t.equalsIgnoreCase("video/dolby-vision")) r.dvCodec = true; } }
            return r;
        }
        static Scan cachedScan(Context c) {
            // (the app's version too: a new version may scan differently, and its answer must not be hidden by the old one's)
            String fp = Build.FINGERPRINT + "|" + BuildConfig.VERSION_CODE;
            android.content.SharedPreferences sp = c.getSharedPreferences("caps", Context.MODE_PRIVATE);
            String v = sp.getString("scan", null);
            if (v != null && v.length() == 7 && fp.equals(sp.getString("fingerprint", null))) {
                Scan r = new Scan(); r.dec4k = v.charAt(0) == '1'; r.av1 = v.charAt(1) == '1'; r.dts = v.charAt(2) == '1'; r.truehd = v.charAt(3) == '1';
                r.ac3 = v.charAt(4) == '1'; r.eac3 = v.charAt(5) == '1'; r.dvCodec = v.charAt(6) == '1';
                Log.i(TAG, "decoder scan from the cache");
                return r;
            }
            long t0 = System.currentTimeMillis();
            Scan r = scan();
            String w = (r.dec4k ? "1" : "0") + (r.av1 ? "1" : "0") + (r.dts ? "1" : "0") + (r.truehd ? "1" : "0") + (r.ac3 ? "1" : "0") + (r.eac3 ? "1" : "0") + (r.dvCodec ? "1" : "0");
            sp.edit().putString("fingerprint", fp).putString("scan", w).apply();
            Log.i(TAG, "decoder scan " + (System.currentTimeMillis() - t0) + " ms (kept for this system build)");
            return r;
        }
        static String describe(MainActivity a) {
            int maxRes = 1080, hdr = 0, dv = 0, av1 = 0, dts = 0, truehd = 0, ac3 = 0, eac3 = 0;
            try {
                Display d = a.getWindowManager().getDefaultDisplay();
                for (Display.Mode m : d.getSupportedModes()) if (Math.min(m.getPhysicalWidth(), m.getPhysicalHeight()) >= 2160) maxRes = 2160;
                // a TV whose own menus are drawn at 1080p lists only that mode, and says its panel's size elsewhere: Media3 knows where
                android.graphics.Point panel = androidx.media3.common.util.Util.getCurrentDisplayModeSize(a, d);
                if (Math.min(panel.x, panel.y) >= 2160 && maxRes < 2160) { maxRes = 2160; Log.i(TAG, "the screen's modes stop at 1080p, its panel is " + panel.x + "x" + panel.y); }
                Display.HdrCapabilities hc = d.getHdrCapabilities();
                if (hc != null) for (int t : hc.getSupportedHdrTypes()) {
                    if (t == Display.HdrCapabilities.HDR_TYPE_HDR10) hdr = 1;
                    if (t == Display.HdrCapabilities.HDR_TYPE_DOLBY_VISION) dv = 1; }
                Scan sc = cachedScan(a);
                if (sc.av1) av1 = 1; if (sc.dts) dts = 1; if (sc.truehd) truehd = 1; if (sc.ac3) ac3 = 1; if (sc.eac3) eac3 = 1;
                // Dolby Vision counts only when the screen reports it: a box's Dolby Vision decoder on an HDR10-only TV (Mi Box S 2nd gen,
                // other Amlogic boxes) ranked Dolby Vision 5 streams first, and those have no HDR10 picture to fall back on
                if (sc.dvCodec && dv == 0) Log.i(TAG, "a Dolby Vision decoder, a screen without it: Dolby Vision not counted");
                // 4K counts only when a decoder takes it too (some boxes put out 4K but decode 1080p only)
                if (maxRes == 2160 && !sc.dec4k) { maxRes = 1080; Log.i(TAG, "the screen takes 4K, no decoder does: 1080p"); }
                androidx.media3.exoplayer.audio.AudioCapabilities ac = androidx.media3.exoplayer.audio.AudioCapabilities.getCapabilities(a);
                if (ac.supportsEncoding(androidx.media3.common.C.ENCODING_DTS)) dts = 1;
                if (ac.supportsEncoding(androidx.media3.common.C.ENCODING_DOLBY_TRUEHD)) truehd = 1;
                if (ac.supportsEncoding(androidx.media3.common.C.ENCODING_AC3)) ac3 = 1;           // passed to a receiver or the TV over HDMI
                if (ac.supportsEncoding(androidx.media3.common.C.ENCODING_E_AC3) || ac.supportsEncoding(androidx.media3.common.C.ENCODING_E_AC3_JOC)) eac3 = 1;
            } catch (Throwable t) { Log.w(TAG, "caps", t); ac3 = eac3 = 1; }   // (unknown: as a TV)
            String s = "maxRes=" + maxRes + ",hdr=" + hdr + ",dv=" + dv + ",av1=" + av1 + ",dts=" + dts + ",truehd=" + truehd + ",ac3=" + ac3 + ",eac3=" + eac3;
            Log.i(TAG, "device caps " + s);
            return s;
        }
    }
}

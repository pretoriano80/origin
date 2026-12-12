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
import android.os.Build;
import android.os.Bundle;
import android.system.Os;
import android.util.Log;
import android.view.Display;
import android.view.DisplayCutout;
import android.view.HapticFeedbackConstants;
import android.view.KeyEvent;
import android.view.InputDevice;
import android.view.MotionEvent;
import android.view.View;
import android.view.ViewGroup;
import android.view.WindowManager;
import android.widget.FrameLayout;
import android.widget.RelativeLayout;

import java.io.File;
import java.io.FileOutputStream;
import java.io.InputStream;
import java.io.OutputStream;
import java.util.Locale;

import org.libsdl.app.SDLActivity;
import org.libsdl.app.SDLSurface;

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

    @Override protected void onCreate(Bundle saved) {
        self = this;
        prepareEnvironment(getIntent());
        pickDrawSize(this, getIntent()); // (before SDL makes its surface)
        super.onCreate(saved);
        if (mBrokenLibraries || mLayout == null) return;
        if (touch) {
            applyBrowse();
            setRequestedOrientation(browseOrientation());
        } else {
            getWindow().addFlags(WindowManager.LayoutParams.FLAG_FULLSCREEN);
            getWindow().getDecorView().setBackgroundColor(Color.BLACK);
        }
        // SDL's surface over the video: translucent, and on the media-overlay layer above the player's SurfaceView
        mSurface.getHolder().setFormat(PixelFormat.TRANSLUCENT);
        mSurface.setZOrderMediaOverlay(true);
        ViewGroup parent = (ViewGroup) mLayout.getParent(); if (parent != null) parent.removeView(mLayout);
        box = new Box(this);
        SbPlayer.attach(this, box);            // the video frame and the subtitle view, under SDL's layout
        box.addView(mLayout, new FrameLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT));
        setContentView(box);
    }

    // the drawing's largest size: 1080p; SB_RES=720 (the launch intent, for testing) draws at 1280x720 and lets the TV's
    // scaler stretch it, films keeping their own surface at full size. (Not the default: the slow frames on a 2 GB TV
    // were the driver copying the vertex buffer, not the pixels - see SB_VTX_CLIENT_ARRAYS in target.h)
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
        boolean light = "720".equals(res);
        if (light) { maxW = 1280; maxH = 720; }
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
       preview (the app's own loop sleeps while it is away, so it is done here) */
    @Override protected void onPause() { super.onPause(); if (touch) SbPlayer.pause(); }
    @Override protected void onStop() { super.onStop(); if (touch) SbPlayer.pause(); }
    @Override protected void onResume() { super.onResume(); SbUpdater.onResume(this); if (touch && film == 1) applyFilm(true); }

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
    public static void uiHaptic() {
        final MainActivity a = self; if (a == null || box == null) return;
        a.runOnUiThread(() -> box.performHapticFeedback(HapticFeedbackConstants.LONG_PRESS));
    }
    /* the room occupied by visible system bars and a camera cutout: "top,bottom,left,right" in window pixels. The C
       side converts these physical pixels to its dp layout units. */
    public static String uiSafeArea() {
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
        try { Intent i = new Intent(Intent.ACTION_VIEW, u); i.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK); a.startActivity(i); return true; }
        catch (Exception e) { Log.w(TAG, "open " + url, e); return false; }
    }
    /* SDL's onDestroy waits for the C main() to return (its store is saved by then) but leaves the process alive, and
       the next launch would run main() again over the last run's C globals ("quitting" still set: the app closed on its
       first frame, issue #1). So the process ends here, and every launch starts a fresh one. */
    @Override protected void onDestroy() {
        SbPlayer.release();
        super.onDestroy();
        Log.i(TAG, "activity gone: ending the process");
        android.os.Process.killProcess(android.os.Process.myPid());
    }
    @Override protected void onNewIntent(Intent i) { super.onNewIntent(i); }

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
            case KeyEvent.KEYCODE_MEDIA_PLAY: m = KeyEvent.KEYCODE_MEDIA_PLAY_PAUSE; break;
            case KeyEvent.KEYCODE_MEDIA_PAUSE: m = KeyEvent.KEYCODE_BREAK; break;
            case KeyEvent.KEYCODE_BUTTON_A: m = KeyEvent.KEYCODE_DPAD_CENTER; break;
            case KeyEvent.KEYCODE_BUTTON_B: m = KeyEvent.KEYCODE_BACK; break;
            default: break;
        }
        int src = e.getSource();
        boolean pad = (src & InputDevice.SOURCE_GAMEPAD) == InputDevice.SOURCE_GAMEPAD || (src & InputDevice.SOURCE_JOYSTICK) == InputDevice.SOURCE_JOYSTICK;
        if (m != k || pad)
            e = new KeyEvent(e.getDownTime(), e.getEventTime(), e.getAction(), m, e.getRepeatCount(), e.getMetaState(), e.getDeviceId(), e.getScanCode(), e.getFlags(), InputDevice.SOURCE_KEYBOARD);
        return super.dispatchKeyEvent(e);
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
            Locale l = getResources().getConfiguration().getLocales().get(0);
            setenv("SB_LOCALE", l.getLanguage() + (l.getCountry().isEmpty() ? "" : "-" + l.getCountry()));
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
        if (st.exists() && stamp.equals(new String(java.nio.file.Files.readAllBytes(st.toPath())))) return;
        long t0 = System.currentTimeMillis();
        deleteTree(dst); dst.mkdirs();
        int n = copyTree(getAssets(), "app", dst);
        try (OutputStream o = new FileOutputStream(st)) { o.write(stamp.getBytes()); }
        Log.i(TAG, "assets: " + n + " files copied in " + (System.currentTimeMillis() - t0) + " ms");
    }
    static int copyTree(AssetManager am, String path, File dst) throws Exception {
        String[] kids = am.list(path); int n = 0;
        if (kids == null || kids.length == 0) {
            dst.getParentFile().mkdirs();
            try (InputStream in = am.open(path); OutputStream out = new FileOutputStream(dst)) {
                byte[] buf = new byte[65536]; int r; while ((r = in.read(buf)) > 0) out.write(buf, 0, r); }
            return 1;
        }
        dst.mkdirs();
        for (String k : kids) n += copyTree(am, path + "/" + k, new File(dst, k));
        return n;
    }
    static void deleteTree(File f) { File[] k = f.listFiles(); if (k != null) for (File c : k) deleteTree(c); f.delete(); }

    /* a 16:9 box in the middle of the screen: every child is laid out in it (a wider screen gets black bars); a phone
       or a tablet: the whole screen */
    static class Box extends FrameLayout {
        int bx, by, bw, bh;
        Box(Context c) { super(c); setBackgroundColor(touch ? PAGE : Color.BLACK); setClipChildren(true); }
        @Override protected void onMeasure(int ws, int hs) {
            int w = MeasureSpec.getSize(ws), h = MeasureSpec.getSize(hs);
            bw = w; bh = w * 9 / 16; if (bh > h) { bh = h; bw = h * 16 / 9; }
            if (touch) { bw = w; bh = h; }
            bx = (w - bw) / 2; by = (h - bh) / 2;
            setMeasuredDimension(w, h);
            for (int i = 0; i < getChildCount(); i++) getChildAt(i).measure(MeasureSpec.makeMeasureSpec(bw, MeasureSpec.EXACTLY), MeasureSpec.makeMeasureSpec(bh, MeasureSpec.EXACTLY));
        }
        @Override protected void onLayout(boolean changed, int l, int t, int r, int b) {
            for (int i = 0; i < getChildCount(); i++) getChildAt(i).layout(bx, by, bx + bw, by + bh);
        }
    }

    /* what the screen and the decoders take, as the C side's SB_TVCAPS ("maxRes=2160,hdr=1,dv=0,av1=1,dts=0,truehd=0") */
    static class Caps {
        static String describe(MainActivity a) {
            int maxRes = 1080, hdr = 0, dv = 0, av1 = 0, dts = 0, truehd = 0, ac3 = 0, eac3 = 0;
            try {
                Display d = a.getWindowManager().getDefaultDisplay();
                for (Display.Mode m : d.getSupportedModes()) if (Math.min(m.getPhysicalWidth(), m.getPhysicalHeight()) >= 2160) maxRes = 2160;
                Display.HdrCapabilities hc = d.getHdrCapabilities();
                if (hc != null) for (int t : hc.getSupportedHdrTypes()) {
                    if (t == Display.HdrCapabilities.HDR_TYPE_HDR10) hdr = 1;
                    if (t == Display.HdrCapabilities.HDR_TYPE_DOLBY_VISION) dv = 1; }
                boolean dec4k = false;   // 4K counts only when a decoder takes it too (some boxes put out 4K but decode 1080p only)
                for (MediaCodecInfo ci : new MediaCodecList(MediaCodecList.REGULAR_CODECS).getCodecInfos()) {
                    if (ci.isEncoder()) continue;
                    for (String t : ci.getSupportedTypes()) if (t.equalsIgnoreCase("video/hevc") || t.equalsIgnoreCase("video/avc")) {
                        try { MediaCodecInfo.VideoCapabilities vc = ci.getCapabilitiesForType(t).getVideoCapabilities(); if (vc != null && vc.isSizeSupported(3840, 2160)) dec4k = true; } catch (Exception ignored) {} }
                    boolean hw = Build.VERSION.SDK_INT >= 29 ? ci.isHardwareAccelerated() : !(ci.getName().startsWith("OMX.google") || ci.getName().startsWith("c2.android"));
                    for (String t : ci.getSupportedTypes()) {
                        if (t.equalsIgnoreCase("video/av01") && hw) av1 = 1;
                        if (t.equalsIgnoreCase("audio/vnd.dts") || t.equalsIgnoreCase("audio/vnd.dts.hd")) dts = 1;
                        if (t.equalsIgnoreCase("audio/true-hd")) truehd = 1;
                        if (t.equalsIgnoreCase("audio/ac3")) ac3 = 1;
                        if (t.equalsIgnoreCase("audio/eac3") || t.equalsIgnoreCase("audio/eac3-joc")) eac3 = 1;
                        if (t.equalsIgnoreCase("video/dolby-vision") && dv == 0 && hdr == 1) dv = 1; } }
                if (maxRes == 2160 && !dec4k) { maxRes = 1080; Log.i(TAG, "the screen takes 4K, no decoder does: 1080p"); }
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

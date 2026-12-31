package tv.stremioorigin.app;

import android.animation.ValueAnimator;
import android.content.Context;
import android.net.Uri;
import android.os.Handler;
import android.os.Looper;
import android.os.SystemClock;
import android.util.Log;
import android.view.SurfaceView;
import android.view.View;
import android.view.ViewGroup;
import android.view.WindowManager;
import android.widget.FrameLayout;

import androidx.annotation.NonNull;
import androidx.annotation.Nullable;
import androidx.media3.common.AudioAttributes;
import androidx.media3.common.C;
import androidx.media3.common.ColorInfo;
import androidx.media3.common.Format;
import androidx.media3.common.MediaItem;
import androidx.media3.common.MediaLibraryInfo;
import androidx.media3.common.MimeTypes;
import androidx.media3.common.PlaybackException;
import androidx.media3.common.Player;
import androidx.media3.common.Timeline;
import androidx.media3.common.TrackGroup;
import androidx.media3.common.TrackSelectionOverride;
import androidx.media3.common.TrackSelectionParameters;
import androidx.media3.common.Tracks;
import androidx.media3.common.VideoSize;
import androidx.media3.common.text.CueGroup;
import androidx.media3.common.util.Util;
import androidx.media3.datasource.DataSource;
import androidx.media3.datasource.DataSpec;
import androidx.media3.datasource.DefaultDataSource;
import androidx.media3.datasource.DefaultHttpDataSource;
import androidx.media3.datasource.HttpDataSource;
import androidx.media3.datasource.TransferListener;
import androidx.media3.exoplayer.DecoderReuseEvaluation;
import androidx.media3.exoplayer.DefaultLoadControl;
import androidx.media3.exoplayer.DefaultRenderersFactory;
import androidx.media3.exoplayer.ExoPlayer;
import androidx.media3.exoplayer.analytics.AnalyticsListener;
import androidx.media3.exoplayer.audio.AudioSink;
import androidx.media3.exoplayer.mediacodec.MediaCodecSelector;
import androidx.media3.exoplayer.mediacodec.MediaCodecUtil;
import androidx.media3.exoplayer.source.DefaultMediaSourceFactory;
import androidx.media3.exoplayer.source.MediaSource;
import androidx.media3.exoplayer.source.TrackGroupArray;
import androidx.media3.ui.SubtitleView;

import java.util.ArrayList;
import java.util.List;
import java.util.Locale;
import java.util.concurrent.atomic.AtomicInteger;

/* The player behind src/platform/android/video_android.c. ExoPlayer lives on the main thread; the C side
   calls these static methods from SDL's thread, so every command is posted, and what the C side reads is a
   snapshot (poll) refreshed here every 50 ms. Rectangles arrive as fractions of the 16:9 box. */
@androidx.annotation.OptIn(markerClass = androidx.media3.common.util.UnstableApi.class)
public final class SbPlayer {
    static final String TAG = "StremioOrigin";
    static final Handler ui = new Handler(Looper.getMainLooper());
    static Context ctx;
    static FrameLayout clip;          // the window (or a crop's destination), clipping
    static SurfaceView surface;       // the picture, sized and placed inside the clip
    static SubtitleView subs;
    static ExoPlayer player;
    static ViewGroup box;

    // the snapshot (guarded by SbPlayer.class)
    static final double[] snap = new double[15];
    static int flags;                 // 1 tracks changed, 2 error changed, 4 HDR changed
    static String err = "", hdr = "", audioList = "", textList = "";
    // on the main thread
    static boolean everReady, firstFrame, seeking, hasError, audioOff;   // audioOff: the sound was switched off because it can't be played here
    static int loadId;                // the C side's number for the load now (the snapshot carries it)
    static boolean startRejected;     // this load's start place was dropped (past the end, or the end came before the length): it began at 0
    static long startMs;              // where the last load was asked to begin (0: at the start); checked against the length once known
    static int vw, vh; static float fps;
    static float[] win = { 0, 0, 1, 1 }; static float[] crop;    // crop: src x,y,w,h (of the frame), dst x,y,w,h (of the box)
    static final List<int[]> audioMap = new ArrayList<>(), textMap = new ArrayList<>();   // our index -> { group, track }
    static ValueAnimator volAnim;
    static int textSel = -1;

    // ---- diagnostics: "[exo]" lines around a seek, for the shared log ----
    // Log.i would only reach logcat; the log a user shares is what the process writes to stderr, so the lines wait here
    // (guarded by SbPlayer.class, at most 100) until video_pump on the C side asks for them (flag 8 of poll) and writes them.
    static final StringBuilder xq = new StringBuilder(); static int xqLines;
    static final java.util.concurrent.atomic.AtomicInteger frames = new java.util.concurrent.atomic.AtomicInteger();   // video frames handed to the screen (counted on the playback thread)
    static final SeekWatchdog seekWd = new SeekWatchdog();
    // A player exception can include the full stream address, including an Xtream login.
    static String logMessage(String s) { return s.contains("://") ? "(address hidden)" : s; }
    static void xlog(String s) {
        synchronized (SbPlayer.class) {
            if (xqLines >= 100) { int k = xq.indexOf("\n"); if (k >= 0) { xq.delete(0, k + 1); xqLines--; } }
            xq.append("[exo] ").append(logMessage(s)).append('\n'); xqLines++; flags |= 8;
        }
    }
    public static String logLines() { synchronized (SbPlayer.class) { String s = xq.toString(); xq.setLength(0); xqLines = 0; return s; } }
    static String sec(long ms) { return String.format(Locale.US, "%.1f", ms / 1000.0); }
    // the Java heap and the native heap in MB: a freeze after a seek is either memory (the heap near its limit) or not
    static String mem() {
        Runtime rt = Runtime.getRuntime();
        return "heap=" + (rt.totalMemory() - rt.freeMemory()) / 1048576 + "/" + rt.maxMemory() / 1048576 + "MB native="
            + android.os.Debug.getNativeHeapAllocatedSize() / 1048576 + "MB";
    }
    static String stateName(int s) {
        switch (s) { case Player.STATE_IDLE: return "IDLE"; case Player.STATE_BUFFERING: return "BUFFERING"; case Player.STATE_READY: return "READY";
            case Player.STATE_ENDED: return "ENDED"; default: return "?" + s; }
    }
    // where the player stands: position, buffered up to, state, loading, playWhenReady
    static String where(ExoPlayer p) {
        return "pos=" + sec(p.getCurrentPosition()) + " buf=" + sec(p.getBufferedPosition()) + " " + stateName(p.getPlaybackState())
            + " loading=" + p.isLoading() + " play=" + p.getPlayWhenReady();
    }
    static final int HTTP_READ_TIMEOUT_MS = 30000;

    // ---- the stall watch (#373): a picture that stops while playing, or a wait that drags on, for the shared log ----
    // Sampled with the snapshot. Asked to play and READY with the position still for 3 s, or BUFFERING for 5 s: one line, then
    // one every 10 s while it lasts (12 at most) and one when it ends, saying how. Each says whether data still came in (bytes)
    // and pictures still went out (frames) since the line before: media in hand with no frames is the TV's player; no bytes
    // with little in hand is the source (with a full buffer the player stops loading on purpose). A player error also prints
    // the last sample, taken at most 50 ms before it: by then the player may have cleared its own state.
    // Bytes received, one count per load: a request is tied to the count current as its opening begins, so one still
    // finishing for the last film adds to that film's count. (One the last film begins in the moment between a load and the
    // player taking it would count here: a diagnostic can live with that.)
    static volatile java.util.concurrent.atomic.AtomicLong loadBytes = new java.util.concurrent.atomic.AtomicLong();
    static final java.util.Map<DataSource, java.util.concurrent.atomic.AtomicLong> transferTo = java.util.Collections.synchronizedMap(new java.util.WeakHashMap<>());
    static final TransferListener COUNT_BYTES = new TransferListener() {
        @Override public void onTransferInitializing(@NonNull DataSource s, @NonNull DataSpec d, boolean net) { transferTo.put(s, loadBytes); }
        @Override public void onTransferStart(@NonNull DataSource s, @NonNull DataSpec d, boolean net) { }
        @Override public void onBytesTransferred(@NonNull DataSource s, @NonNull DataSpec d, boolean net, int n) {
            java.util.concurrent.atomic.AtomicLong c = transferTo.get(s); if (c != null) c.addAndGet(n); }
        @Override public void onTransferEnd(@NonNull DataSource s, @NonNull DataSpec d, boolean net) { transferTo.remove(s); }
    };
    static long loadAt;                     // uptime of the last load
    static int wKind;                       // the stall watched: 0 none, 1 the clock stopped, 2 buffering
    static long wPos = -1, wSince, wLogAt, wBytes; static int wFrames, wLines; static boolean wTried;
    static long sBuf, sAhead; static int sState; static boolean sLoading;   // the last sample (wPos is its position)
    // the player's own events (loading, underruns) are logged after a seek, in a load's first 30 s and in a stall
    static boolean watched() { return seekWd.afterSeek() || SystemClock.uptimeMillis() - loadAt < 30000 || wLines > 0; }
    static String kb(long b) { return b < 10240 ? b + "B" : b / 1024 + "KB"; }
    // a stall that was logged ends: how
    static void stallEnd(String how) {
        if (wLines > 0) xlog((wKind == 1 ? "clock" : "buffering") + " stall " + how + " after " + sec(SystemClock.uptimeMillis() - wSince) + " s"
            + (player != null ? ": " + where(player) : ""));
        wKind = 0; wLines = 0;
    }
    static String lastSample() {
        long now = SystemClock.uptimeMillis();
        return "last seen pos=" + sec(wPos) + " buf=" + sec(sBuf) + " ahead=" + sec(sAhead) + " " + stateName(sState) + " loading=" + sLoading
            + (wKind != 0 ? (wKind == 1 ? " clock still " : " buffering ") + sec(now - wSince) + " s" : "")
            + " frames+" + (frames.get() - wFrames) + " bytes+" + kb(loadBytes.get() - wBytes) + " load " + loadId + " " + sec(now - loadAt) + " s ago";
    }
    static void stallWatch(ExoPlayer p) {
        long now = SystemClock.uptimeMillis(), pos = p.getCurrentPosition();
        int s = p.getPlaybackState();
        if (!hasError) { sBuf = p.getBufferedPosition(); sAhead = p.getTotalBufferedDuration(); sState = s; sLoading = p.isLoading(); }
        boolean want = !playerPreview && !hasError && p.getPlayWhenReady() && p.getPlaybackSuppressionReason() == Player.PLAYBACK_SUPPRESSION_REASON_NONE;
        int kind = !want ? 0 : s == Player.STATE_BUFFERING ? 2 : s == Player.STATE_READY && pos == wPos ? 1 : 0;
        if (kind != wKind) {
            if (wLines > 0) stallEnd(hasError ? "ended in an error" : !p.getPlayWhenReady() ? "ended by a pause or stop"
                : p.getPlaybackSuppressionReason() != Player.PLAYBACK_SUPPRESSION_REASON_NONE ? "ended by a suppression"
                : s == Player.STATE_IDLE || s == Player.STATE_ENDED ? "ended (" + stateName(s) + ")" : "over");
            wKind = kind; wSince = now; wLines = 0; wFrames = frames.get(); wBytes = loadBytes.get(); wTried = false;
        }
        // a clock stall with Dolby passed through: decoded and reopened, once per stall, unless a seek's own watch has it
        // (posted: stop() calls the listeners at once, and they come back here through refresh)
        if (kind == 1 && !wTried && now - wSince >= 3000 && !passthroughOff && !decodeFailed && MainActivity.resumed && !(seekWd.afterSeek() && seekWd.monitor)) {
            wTried = true; int load = loadId; ui.post(() -> passthroughReopen(p, pos, load));
        }
        // decoded since a switch: kept for this TV once the same film has played 5 s from a new decoded sound output
        if (keepMs >= 0 && keepPcm && !audioOff && loadId == keepLoad && audioIn != null && hasDecoder(audioIn) && s == Player.STATE_READY && !outPassthrough
            && wPos >= 0 && pos > wPos && pos - wPos < 1000 && (keepMs += pos - wPos) > 5000) {
            keepMs = -1;
            ctx.getSharedPreferences("player", Context.MODE_PRIVATE).edit().putString(PASSTHROUGH_STOPS, android.os.Build.FINGERPRINT).apply();
            xlog("the sound decoded here plays: kept for this TV");
        }
        if (!hasError) wPos = pos;
        if (kind == 0 || now - wSince < (kind == 1 ? 3000 : 5000) || (wLines > 0 && now - wLogAt < 10000) || wLines >= 12) return;
        int f = frames.get(); long b = loadBytes.get();
        xlog((kind == 1 ? "clock stopped" : "buffering") + " for " + sec(now - wSince) + " s, " + sec(now - loadAt) + " s after the load: " + where(p)
            + " ahead=" + sec(sAhead) + " frames+" + (f - wFrames) + " bytes+" + kb(b - wBytes) + (wLines == 0 ? " " + mem() : ""));
        wFrames = f; wBytes = b; wLogAt = now; wLines++;
    }

    // ---- #373: Dolby sound passed to the TV as it is (passthrough) that stops the clock ----
    // A MediaTek TV sending Dolby to its own speakers plays a film's first sound output, then about one buffer (2 s) of each
    // new one (a seek, a reopen, a resume) and no more: READY, playing, the position still, and a reopen froze the same way.
    // The same TV played and seeked with the sound decoded here (its 3.3.3 log). So the first time the clock stops with Dolby
    // passthrough, Dolby is decoded here (SbVideo.Sound) where this device has a decoder for the format; once that has played
    // 5 s it is kept for this system build. If decoding fails, the sound goes back to passthrough for good in this run.
    static volatile boolean passthroughOff, testFrozenSound;   // (read on the playback thread)
    static boolean outPassthrough;   // the last sound output made was passthrough (set as each is made: a late release can't undo it)
    static int outLoad;              // ... and the load it was made for
    static boolean decodeFailed;     // decoding here failed in this run: no more switching
    static long keepMs = -1;         // since a switch: ms played decoded (-1: no switch waiting to be kept)
    static int keepLoad; static boolean keepPcm;   // the load that switched; a PCM output was made after the switch
    static Format audioIn;           // the sound's input format now (kept here: the player drops its own when a renderer stops)
    static final String PASSTHROUGH_STOPS = "passthroughStops";  // (the build it happened on, in the "player" preferences)
    static final java.util.Map<String, Boolean> decoders = new java.util.concurrent.ConcurrentHashMap<>();
    // this Dolby format can be decoded here: by the app's own FFmpeg decoder (every device; a MediaTek TV keeps its Dolby
    // decoder inside its sound system, out of the apps' reach: #373's 3.3.8 log), or a decoder of the device's that takes
    // its channels and rate. Dev builds' frozen-sound test: any format
    static boolean hasDecoder(Format f) {
        if (!testFrozenSound && (f.sampleMimeType == null || !dolby(f.sampleMimeType))) return false;
        return decodable(f);
    }
    // any compressed sound a decoder here takes (Stereo sound decodes them all)
    static boolean decodable(Format f) {
        String m = f.sampleMimeType;
        if (m == null || MimeTypes.AUDIO_RAW.equals(m)) return false;
        return ffmpegDecodes(m) || deviceDecodes(f);
    }
    static boolean dolby(String m) { return MimeTypes.AUDIO_AC3.equals(m) || MimeTypes.AUDIO_E_AC3.equals(m) || MimeTypes.AUDIO_E_AC3_JOC.equals(m); }
    static boolean ffmpegDecodes(String m) {
        try { return androidx.media3.decoder.ffmpeg.FfmpegLibrary.isAvailable() && androidx.media3.decoder.ffmpeg.FfmpegLibrary.supportsFormat(m); }
        catch (Throwable t) { return false; }   // (its library failed to load)
    }
    static boolean deviceDecodes(Format f) {
        String k = f.sampleMimeType + "/" + f.channelCount + "/" + f.sampleRate;
        Boolean v = decoders.get(k);
        if (v == null) {
            try {
                v = false;
                for (androidx.media3.exoplayer.mediacodec.MediaCodecInfo i : MediaCodecUtil.getDecoderInfosSoftMatch(MediaCodecSelector.DEFAULT, f, false, false))
                    if (i.isFormatSupported(f)) { v = true; break; }
                decoders.put(k, v);
            } catch (MediaCodecUtil.DecoderQueryException e) { return false; }   // (not kept: asked again next time)
        }
        return v;
    }
    // for the log, with each film (the logs roll): the device's own Dolby decoders and the app's FFmpeg one
    static void logDecoders() {
        StringBuilder s = new StringBuilder("Dolby decoders: device");
        for (String m : new String[] { MimeTypes.AUDIO_AC3, MimeTypes.AUDIO_E_AC3, MimeTypes.AUDIO_E_AC3_JOC }) {
            s.append(' ').append(m.substring(6)).append('=');
            try {
                List<androidx.media3.exoplayer.mediacodec.MediaCodecInfo> l = MediaCodecUtil.getDecoderInfos(m, false, false);
                if (l.isEmpty()) s.append("none");
                for (int i = 0; i < l.size(); i++) s.append(i > 0 ? "," : "").append(l.get(i).name);
            } catch (MediaCodecUtil.DecoderQueryException e) { s.append("?"); }
        }
        String v = null;
        try { if (androidx.media3.decoder.ffmpeg.FfmpegLibrary.isAvailable()) v = androidx.media3.decoder.ffmpeg.FfmpegLibrary.getVersion(); } catch (Throwable t) { /* not loaded */ }
        s.append("; FFmpeg ").append(v != null ? v + " ac3=" + ffmpegDecodes(MimeTypes.AUDIO_AC3) + " eac3=" + ffmpegDecodes(MimeTypes.AUDIO_E_AC3) : "not available");
        xlog(s.toString());
    }
    static boolean decodeHere(Format f) { return stereo ? decodable(f) : passthroughOff && hasDecoder(f); }
    // the clock stopped: with Dolby going out as passthrough and a decoder here for it, it is decoded from now on. True when
    // that switch is made now: the caller reopens the item at reopenAt, which makes the sound output again
    static boolean dropPassthrough(ExoPlayer p, String who, long reopenAt) {
        Format a = p.getAudioFormat();
        if (a == null) a = audioIn;   // (the player's own can be gone a moment)
        String no = passthroughOff ? "the sound is already decoded here" : decodeFailed ? "decoding here failed before"
            : !(outPassthrough || testFrozenSound) ? "the sound goes out decoded (pcm)" : a == null ? "no sound format"
            : !hasDecoder(a) ? "no decoder here for " + a.sampleMimeType : null;
        if (no != null) {   // (once per stall: the log says why nothing was switched)
            xlog(who + ": the clock stopped; not switched: " + no);
            return false;
        }
        passthroughOff = true; keepMs = 0; keepLoad = loadId; keepPcm = false;
        seekWd.hardSeeks = false;   // (they were for this freeze: decoded, a plain seek plays)
        xlog(who + ": the clock stopped with the sound (" + a.sampleMimeType + " " + a.channelCount + " ch) passed to the TV as it is: it is decoded here now; reopening at " + sec(reopenAt));
        return true;
    }
    // a clock stall outside a seek's own watch (a start, a resume, a seek's late freeze): reopened where it stopped, decoded
    static void passthroughReopen(ExoPlayer p, long at, int load) {
        if (p != player || load != loadId || hasError || !MainActivity.resumed || !p.getPlayWhenReady() || p.getPlaybackState() != Player.STATE_READY
            || p.getCurrentPosition() != at || (seekWd.afterSeek() && seekWd.monitor)) { wTried = false; return; }   // (tried again when it can be)
        if (!dropPassthrough(p, "clock", at)) return;
        seekWd.end();
        seeking = true;
        p.stop(); p.seekTo(at); p.prepare();
        refresh();
    }
    // the sound decoded here failed: back to passthrough (and nothing kept), the film reopened where it was. True when done
    static boolean decodeFailedHere(ExoPlayer p, PlaybackException e) {
        // the compressed format the renderer failed on decides (a decoder that fails to start comes before the input format is
        // reported); without one (none, or the PCM the sink was given), the last input format
        Format rf = e instanceof androidx.media3.exoplayer.ExoPlaybackException ? ((androidx.media3.exoplayer.ExoPlaybackException) e).rendererFormat : null;
        Format f = rf != null && rf.sampleMimeType != null && !MimeTypes.AUDIO_RAW.equals(rf.sampleMimeType) ? rf : audioIn;
        if (stereo || !passthroughOff || decodeFailed || f == null || !hasDecoder(f)) return false;   // (Stereo sound: nothing to go back to)
        passthroughOff = false; decodeFailed = true; keepMs = -1;
        ctx.getSharedPreferences("player", Context.MODE_PRIVATE).edit().remove(PASSTHROUGH_STOPS).apply();
        long pos = p.getCurrentPosition();
        xlog("decoding the sound here failed (" + e.getErrorCodeName() + "): passed to the TV as it is again, reopening at " + sec(pos));
        p.seekTo(pos); p.prepare(); refresh();
        return true;
    }
    // the error the C side reads as a unit: the flag, the text and the state
    static void fail(String m) {
        hasError = true;
        synchronized (SbPlayer.class) { err = m; flags |= 2; }
        refresh();
    }

    static void attach(Context c, ViewGroup b) {
        ctx = c; box = b;
        clip = new FrameLayout(c); clip.setClipChildren(true);
        surface = new SurfaceView(c);
        clip.addView(surface, new FrameLayout.LayoutParams(0, 0));
        SbVideo.watch(surface);
        subs = new SubtitleView(c); subs.setUserDefaultStyle(); subs.setUserDefaultTextSize();
        // the clip goes in a full-box frame so it can be placed anywhere inside
        FrameLayout holder = new FrameLayout(c) {
            @Override protected void onLayout(boolean ch, int l, int t, int r, int bt) { super.onLayout(ch, l, t, r, bt); place(); }
        };
        holder.addView(clip, new FrameLayout.LayoutParams(0, 0));
        b.addView(holder, new FrameLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT));
        b.addView(subs, new FrameLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT));
        clip.setVisibility(View.INVISIBLE);
        ticking = true; ui.post(tick);
    }
    static void release() { ui.removeCallbacksAndMessages(null); ticking = false; restoreMode(); if (player != null) { player.release(); player = null; } }

    // ExoPlayer keeps what it has buffered in byte arrays on the Java heap, up to about 140 MB for a film (the default size for
    // video and sound together). A 1 GB stick or a box with a small heap (issues #47, #43) can spend its heap on that and thrash in
    // the garbage collector or run out. There the buffer is capped at a third of the heap (never below 32 MB: a high-bitrate
    // remux still needs a few seconds); a device with room keeps the default, and the time limits stay the default 50 s
    static final long DEFAULT_BUFFER_BYTES = 140L << 20, MIN_CAPPED_BUFFER_BYTES = 32L << 20;
    static DefaultLoadControl filmLoadControl() {
        long heap = Runtime.getRuntime().maxMemory();   // Long.MAX_VALUE when the heap has no limit
        long ram = 0; boolean lowRam = false;
        try {
            android.app.ActivityManager am = (android.app.ActivityManager) ctx.getSystemService(Context.ACTIVITY_SERVICE);
            android.app.ActivityManager.MemoryInfo mi = new android.app.ActivityManager.MemoryInfo();
            am.getMemoryInfo(mi); ram = mi.totalMem >> 20; lowRam = am.isLowRamDevice();
        } catch (Exception e) { /* unknown: judged by the heap alone */ }
        String over = MainActivity.env.get("SB_MEMMB");   // the development override the C side and pickDrawSize honour
        if (over != null) try { ram = Long.parseLong(over.trim()); } catch (NumberFormatException e) { }
        boolean low = lowRam || (ram > 0 && ram < 1500) || heap <= (256L << 20);
        long cap = Math.max(MIN_CAPPED_BUFFER_BYTES, heap / 3);
        if (!low || cap >= DEFAULT_BUFFER_BYTES) { xlog("buffer: default (heap " + (heap >> 20) + " MB, ram " + ram + " MB)"); return null; }
        xlog("buffer: capped at " + (cap >> 20) + " MB (heap " + (heap >> 20) + " MB, ram " + ram + " MB, lowRam " + lowRam + ")");
        return new DefaultLoadControl.Builder().setTargetBufferBytes((int) cap).build();
    }

    // what a load plays, read by Media3's own rules for its address and type; the file's own frame rate goes to `rate`. It throws
    // for an address of a kind this app has no part for (RTSP, Smooth Streaming)
    static MediaSource source(MediaItem item, SbVideo.FileRate rate) {
        DefaultHttpDataSource.Factory http = new DefaultHttpDataSource.Factory()
            .setAllowCrossProtocolRedirects(true).setConnectTimeoutMs(15000).setReadTimeoutMs(HTTP_READ_TIMEOUT_MS)
            .setUserAgent("StremioOrigin (Android; native)").setTransferListener(COUNT_BYTES);
        return new DefaultMediaSourceFactory(new DefaultDataSource.Factory(ctx, http), rate).createMediaSource(item);
    }

    static boolean playerPreview; // the player was made for a preview (a trailer behind a card): its small buffer
    static SbVideo.Diag diag;       // the picture's diagnostics, and its watch for sound with no picture
    static ExoPlayer make(boolean preview) {
        DefaultRenderersFactory rf = new SbVideo.Renderers(ctx).setEnableDecoderFallback(true);   // (it adds the FFmpeg audio renderer)
        ExoPlayer.Builder b = new ExoPlayer.Builder(ctx, rf);   // (each load makes its own source: source())
        if (!preview) { DefaultLoadControl lc = filmLoadControl(); if (lc != null) b.setLoadControl(lc); }
        // a preview buffers 10 s at most, not the default 50 s: it downloaded several MB at full speed the moment a card
        // was rested on, and the posters of the rows being scrolled waited behind it (3x slower in the scroll test)
        if (preview) b.setLoadControl(new DefaultLoadControl.Builder().setBufferDurationsMs(4000, 10000, 1500, 3000).build());
        // a film asks for audio focus and stops when the headphones come out: without these another app's sound (music, a call, the
        // assistant) played over it, and a Bluetooth headset going away moved the film's sound to the loudspeaker. A preview is
        // left out: it is a trailer behind a card, and taking the focus would silence the user's music at every card
        if (!preview) b.setAudioAttributes(AudioAttributes.DEFAULT, true).setHandleAudioBecomingNoisy(true);
        playerPreview = preview;
        if (!preview) {
            boolean dev = BuildConfig.DEV_HOOKS;
            testFrozenSound = dev && "1".equals(MainActivity.env.get("SB_TEST_FROZEN_SOUND"));
            if (!decodeFailed && (android.os.Build.FINGERPRINT.equals(ctx.getSharedPreferences("player", Context.MODE_PRIVATE).getString(PASSTHROUGH_STOPS, null))
                || dev && "1".equals(MainActivity.env.get("SB_DECODE_DOLBY")))) passthroughOff = true;
        }
        ExoPlayer p = b.build();
        if (!preview) { xlog("Media3 " + MediaLibraryInfo.VERSION + (passthroughOff ? "; Dolby sound is decoded here: passed to this TV as it is, it stopped the clock (#373)" : "")
            + (stereo ? "; Stereo sound: every sound a decoder here takes is decoded here, more than 2 channels mixed down to 2" : "")); logDecoders(); }
        p.setVideoSurfaceView(surface);
        p.addListener(new Player.Listener() {
            @Override public void onPlaybackStateChanged(int s) {
                if (s == Player.STATE_READY || s == Player.STATE_ENDED) checkStart();
                if (s == Player.STATE_READY) { everReady = true; seeking = false; }
                if (player != null) xlog("state " + stateName(s) + " pos=" + sec(player.getCurrentPosition()));
                keepAwake(); refresh(); }
            @Override public void onTimelineChanged(@NonNull Timeline t, int reason) { checkStart(); }
            @Override public void onPositionDiscontinuity(@NonNull Player.PositionInfo o, @NonNull Player.PositionInfo n, int reason) {
                if (reason == Player.DISCONTINUITY_REASON_SEEK || reason == Player.DISCONTINUITY_REASON_SEEK_ADJUSTMENT)
                    xlog((reason == Player.DISCONTINUITY_REASON_SEEK ? "seek position discontinuity" : "seek adjustment discontinuity") + ": " + sec(o.positionMs) + " -> " + sec(n.positionMs)); }
            @Override public void onIsLoadingChanged(boolean loading) { if (player != null && watched()) xlog("loading="+ loading + " buf=" + sec(player.getBufferedPosition())); }
            @Override public void onPlayWhenReadyChanged(boolean play, int reason) { keepAwake(); xlog("play=" + play + " reason=" + reason); }   // 1 user, 2 focus lost, 3 noisy, 4 remote, 5 end of item, 6 suppressed too long
            @Override public void onPlaybackSuppressionReasonChanged(int r) { xlog("suppression=" + r); }   // 0 none, 1 transient focus loss
            @Override public void onIsPlayingChanged(boolean playing) { keepAwake(); refresh(); }
            @Override public void onRenderedFirstFrame() { firstFrame = true; clip.setVisibility(View.VISIBLE); refresh(); }
            @Override public void onVideoSizeChanged(@NonNull VideoSize v) { vw = v.width; vh = v.height; place(); refresh(); }
            @Override public void onTracksChanged(@NonNull Tracks t) { tracksChanged(t); }
            @Override public void onPlayerError(@NonNull PlaybackException e) {
                // the sound alone can't be played (a codec this device lacks): the picture goes on without it, as the TV's own
                // player does; the app sees "audio unsupported" and offers what it can (another track, another stream)
                String all = String.valueOf(e.getMessage()) + " " + (e.getCause() != null ? e.getCause().toString() : "");
                boolean soundErr = all.contains("AudioRenderer") || e.errorCode == PlaybackException.ERROR_CODE_AUDIO_TRACK_INIT_FAILED || e.errorCode == PlaybackException.ERROR_CODE_AUDIO_TRACK_WRITE_FAILED;
                if (soundErr && player != null && decodeFailedHere(player, e)) return;
                if (!audioOff && player != null && (all.contains("AudioRenderer") || e.errorCode == PlaybackException.ERROR_CODE_AUDIO_TRACK_INIT_FAILED || e.errorCode == PlaybackException.ERROR_CODE_AUDIO_TRACK_WRITE_FAILED)) {
                    Log.w(TAG, "player: the sound can't be played here (" + e.getErrorCodeName() + "): the picture goes on without it");
                    audioOff = true; keepMs = -1; long pos = player.getCurrentPosition();   // (no sound: nothing to keep)
                    player.setTrackSelectionParameters(player.getTrackSelectionParameters().buildUpon().setTrackTypeDisabled(C.TRACK_TYPE_AUDIO, true).build());
                    player.seekTo(pos); player.prepare(); player.play(); refresh(); return; }
                if (retrySeek(e)) return;
                String m = e.getErrorCodeName() + (e.getMessage() != null ? ": " + e.getMessage() : "");
                Throwable c = e.getCause(); if (c != null && c.getMessage() != null) m += " (" + c.getMessage() + ")";
                Log.w(TAG, "player error " + logMessage(m)); fail(m); }
            @Override public void onCues(@NonNull CueGroup g) { subs.setCues(g.cues); }
        });
        diag = new SbVideo.Diag(); p.addAnalyticsListener(diag);
        p.setVideoFrameMetadataListener((long pts, long releaseNs, @NonNull androidx.media3.common.Format f, android.media.MediaFormat mf) -> {
            frames.incrementAndGet();
            FilmRate m = meter;
            float r = m != null ? m.add(pts) : 0;
            if (r > 0) ui.post(() -> { if (m == meter) { meter = null; fps = r; xlog("frame rate: " + r + " by the times of the first pictures"); matchMode(r); refresh(); } });
        });
        p.addAnalyticsListener(new AnalyticsListener() {
            @Override public void onVideoDecoderInitialized(@NonNull AnalyticsListener.EventTime t, @NonNull String name, long at, long initMs) { xlog("video decoder " + name + " ready in " + initMs + " ms"); }
            @Override public void onDroppedVideoFrames(@NonNull AnalyticsListener.EventTime t, int dropped, long elapsedMs) { if (dropped > 0 && watched()) xlog("dropped " + dropped + " video frames in " + elapsedMs + " ms"); }
            // the sound's way out: decoded here (pcm) or handed to the TV as it is (passthrough), and when it starves
            @Override public void onAudioInputFormatChanged(@NonNull AnalyticsListener.EventTime t, @NonNull Format f, @Nullable DecoderReuseEvaluation r) {
                audioIn = f;
                xlog("audio in " + f.sampleMimeType + " " + f.channelCount + " ch " + f.sampleRate + " Hz" + (f.bitrate > 0 ? " " + f.bitrate / 1000 + " kbps" : "")); }
            @Override public void onAudioDecoderInitialized(@NonNull AnalyticsListener.EventTime t, @NonNull String name, long at, long initMs) { xlog("audio decoder " + name); }
            @Override public void onAudioTrackInitialized(@NonNull AnalyticsListener.EventTime t, @NonNull AudioSink.AudioTrackConfig c) {
                outPassthrough = !Util.isEncodingLinearPcm(c.encoding); outLoad = loadId;
                if (keepMs >= 0 && !outPassthrough) keepPcm = true;
                xlog("audio out " + (Util.isEncodingLinearPcm(c.encoding) ? "pcm" : "passthrough") + " encoding " + c.encoding + " " + c.sampleRate + " Hz buffer " + c.bufferSize + " B"
                    + (c.tunneling ? " tunneled" : "") + (c.offload ? " offload" : "")); }
            @Override public void onAudioUnderrun(@NonNull AnalyticsListener.EventTime t, int size, long sizeMs, long sinceFeedMs) { if (watched()) xlog("audio underrun (" + sinceFeedMs + " ms since fed)"); }
            @Override public void onAudioTrackReleased(@NonNull AnalyticsListener.EventTime t, @NonNull AudioSink.AudioTrackConfig c) { xlog("audio out released"); }
            // what a freeze or a failure was: the decoder (MediaCodec) failing, the sound sink, a request that failed (a stalled link
            // or the local P2P server), or the player itself (with the memory at that moment: a Java out-of-memory shows here)
            @Override public void onVideoCodecError(@NonNull AnalyticsListener.EventTime t, @NonNull Exception e) { xlog("video codec error: " + e + " " + mem()); }
            @Override public void onAudioCodecError(@NonNull AnalyticsListener.EventTime t, @NonNull Exception e) { xlog("audio codec error: " + e + " " + mem()); }
            @Override public void onAudioSinkError(@NonNull AnalyticsListener.EventTime t, @NonNull Exception e) { xlog("audio sink error: " + e + " " + mem()); }
            @Override public void onLoadError(@NonNull AnalyticsListener.EventTime t, @NonNull androidx.media3.exoplayer.source.LoadEventInfo li, @NonNull androidx.media3.exoplayer.source.MediaLoadData md, @NonNull java.io.IOException e, boolean canceled) {
                xlog("load error: " + e + (canceled ? " (the load is cancelled)" : "") + (player != null ? " " + where(player) : "")); }
            @Override public void onPlayerError(@NonNull AnalyticsListener.EventTime t, @NonNull PlaybackException e) { xlog("player error " + e.getErrorCodeName() + ": " + e.getMessage() + " cause=" + e.getCause() + " " + mem() + " " + lastSample()); }
        });
        return p;
    }
    // a seek past what is buffered opens a new request, and the server may refuse or drop it (a busy link, a second connection to it,
    // a reset): the same seek is asked once more instead of ending the film. Only while that seek has not landed, only for network
    // errors that can pass (a codec or format error, or a 4xx, would fail again), and once per seek, so it can't loop
    static boolean retrySeek(PlaybackException e) {
        if (player == null || !seeking || seekWd.retried) return false;
        int c = e.errorCode;
        if (c != PlaybackException.ERROR_CODE_IO_UNSPECIFIED && c != PlaybackException.ERROR_CODE_IO_NETWORK_CONNECTION_FAILED
            && c != PlaybackException.ERROR_CODE_IO_NETWORK_CONNECTION_TIMEOUT && c != PlaybackException.ERROR_CODE_IO_BAD_HTTP_STATUS) return false;
        if (c == PlaybackException.ERROR_CODE_IO_BAD_HTTP_STATUS) {
            // a 4xx other than 429 (401, 403, 404, 416) gets the same answer next time, and every prepare() restarts the whole retry cycle
            Throwable t = e.getCause();
            int st = t instanceof HttpDataSource.InvalidResponseCodeException ? ((HttpDataSource.InvalidResponseCodeException) t).responseCode : 0;
            if (st != 0 && st != 429 && st < 500) return false;
        }
        Log.w(TAG, "player: " + e.getErrorCodeName() + " while seeking: the seek is tried once more");
        seekWd.retryOnce(player, player.getCurrentPosition(), false);
        return true;
    }
    // the screen stays on from the moment a film is asked to play until it ends, a pause or an error: not only while frames run
    // (isPlaying is false while it loads), or a slow start, which takes longer than a phone's screen timeout, let the screen go
    // off and the film was paused behind it (a phone stops what plays when it goes to the back)
    static void keepAwake() {
        ExoPlayer p = player;
        if (p == null || playerPreview) {
            keepOn(p != null && p.isPlaying()); // A card preview only keeps the screen on while it plays.
            return;
        }
        int s = p.getPlaybackState();
        keepOn(p.getPlayWhenReady() && s != Player.STATE_IDLE && s != Player.STATE_ENDED);
    }
    static void keepOn(boolean on) {
        MainActivity a = MainActivity.self; if (a == null) return;
        if (on) a.getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON); else a.getWindow().clearFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
    }

    // ---- Settings > Audio > Stereo sound (#490; off by default) ----
    // For a box or TV that plays nothing above 2.0: no sound is passed to the TV as it is (every format a decoder here takes,
    // the device's or the app's FFmpeg one, is decoded here: decodeHere), and decoded sound of more than two channels is
    // mixed down to two before the AudioTrack (SbVideo.Stereo, on both sinks). Set by the C side at each load; the sinks
    // read it as each sound output is made, so a change applies from the next film
    static volatile boolean stereo, voices;   // (voices: Clearer voices, which are made in the stereo mix)
    public static void setStereo(boolean on, boolean clear) {
        if (on != stereo || clear != voices) xlog("Stereo sound " + (on ? clear ? "on, voices up" : "on" : "off"));
        stereo = on;
        voices = clear;
    }

    // ---- the TV's refresh rate following the film (Settings > Playback, off by default; TVs only) ----
    // Media3 asks the system for the film's rate only where the switch is seamless, which on most boxes means never: a 24 fps
    // film on a 60 Hz output judders. With the setting on, the window asks for the display mode of the same resolution whose
    // rate is the film's or a multiple of it, as other TV players do; the screen goes black for a moment while the TV
    // switches. Leaving the film (or loading a card's preview) hands the choice back to the system: its own mode returns.
    // The rate comes from Media3 (MP4, a stream that states it), from a Matroska file's own header (fileRate), or, with neither,
    // from the times of the first pictures (meter). That last switch comes some 3 s into the picture, or not at all.
    static volatile boolean matchRate;
    static SbVideo.FileRate fileRate;       // this load's file
    static volatile FilmRate meter;         // this load's first pictures (null: nothing to work out)
    static int modeAsked;             // the mode this window asked for (0: none, the system decides)
    public static void setMatchRate(boolean on) { matchRate = on; if (!on) ui.post(SbPlayer::restoreMode); }
    static void matchMode(float rate) {
        MainActivity a = MainActivity.self;
        if (!matchRate || playerPreview || MainActivity.touch || a == null || rate < 10 || android.os.Build.VERSION.SDK_INT < 23) return;
        android.view.Display d = a.getWindowManager().getDefaultDisplay();
        android.view.Display.Mode cur = d.getMode(), best = null; double bestErr = 0.005;
        for (android.view.Display.Mode m : d.getSupportedModes()) {
            if (m.getPhysicalWidth() != cur.getPhysicalWidth() || m.getPhysicalHeight() != cur.getPhysicalHeight()) continue;
            double k = Math.max(1, Math.round(m.getRefreshRate() / rate)), err = Math.abs(m.getRefreshRate() - k * rate) / m.getRefreshRate();
            // the closest rate wins; between equally close ones the lowest (24 Hz before 48 or 72)
            if (err < bestErr - 1e-6 || (best != null && Math.abs(err - bestErr) <= 1e-6 && m.getRefreshRate() < best.getRefreshRate())) { best = m; bestErr = err; }
        }
        if (best == null) { xlog("refresh rate: no mode for " + rate + " fps at " + cur.getPhysicalWidth() + "x" + cur.getPhysicalHeight()); return; }
        if (best.getModeId() == modeAsked || (modeAsked == 0 && best.getModeId() == cur.getModeId())) return;
        modeAsked = best.getModeId();
        WindowManager.LayoutParams lp = a.getWindow().getAttributes(); lp.preferredDisplayModeId = modeAsked; a.getWindow().setAttributes(lp);
        xlog("refresh rate: " + rate + " fps, the TV asked for " + best.getRefreshRate() + " Hz (was " + cur.getRefreshRate() + " Hz)");
    }
    // (after a film, a moment later: the next episode loads first and keeps the mode, with no second black screen)
    static final Runnable restoreLater = SbPlayer::restoreMode;
    static void restoreMode() {
        ui.removeCallbacks(restoreLater);
        MainActivity a = MainActivity.self;
        if (modeAsked == 0 || a == null) return;
        modeAsked = 0;
        WindowManager.LayoutParams lp = a.getWindow().getAttributes(); lp.preferredDisplayModeId = 0; a.getWindow().setAttributes(lp);
        Log.i(TAG, "refresh rate: the system's own mode again");
    }

    // ---- commands from C ----
    public static void load(String url, double startSec, int id) {
        ui.post(() -> {
            loadId = id; startRejected = false;
            stallEnd("ended by a new load"); wPos = -1; loadAt = SystemClock.uptimeMillis();   // (a stall or a transfer of the last load is not this one's)
            audioIn = null; keepMs = -1;   // (a switch not yet kept is kept only by the film that made it)
            loadBytes = new java.util.concurrent.atomic.AtomicLong(); wBytes = 0; wFrames = frames.get();
            String lu0 = url.toLowerCase(Locale.ROOT);
            boolean preview = lu0.contains("imdb-video.") || lu0.contains("media-imdb.com");
            seekWd.end(); seekWd.hardSeeks = false;
            if (player != null && playerPreview != preview) { player.release(); player = null; } // (the other buffer size)
            if (player == null) player = make(preview);
            if (preview) restoreMode(); else ui.removeCallbacks(restoreLater);   // (a card's trailer: the system's own mode)
            everReady = firstFrame = seeking = hasError = audioOff = false; vw = vh = 0; fps = 0; textSel = -1;
            fileRate = new SbVideo.FileRate(); meter = matchRate && !preview && !MainActivity.touch ? new FilmRate() : null;
            clip.setVisibility(View.INVISIBLE); subs.setCues(new ArrayList<>());
            synchronized (SbPlayer.class) { err = ""; hdr = ""; audioList = ""; textList = ""; flags |= 7; }
            audioMap.clear(); textMap.clear();
            MediaItem.Builder mb = new MediaItem.Builder().setUri(Uri.parse(url));
            String lu = url.toLowerCase(Locale.ROOT);
            if (lu.contains(".m3u8") || lu.contains("/hls/") || lu.contains("format=m3u8")) mb.setMimeType(MimeTypes.APPLICATION_M3U8);
            else if (lu.contains(".mpd")) mb.setMimeType(MimeTypes.APPLICATION_MPD);
            player.setTrackSelectionParameters(player.getTrackSelectionParameters().buildUpon().clearOverrides()
                .setTrackTypeDisabled(C.TRACK_TYPE_TEXT, true).setTrackTypeDisabled(C.TRACK_TYPE_AUDIO, false).build());
            // the place the film is resumed at goes in with the media item: the first request already asks for it (progressive: a
            // range, HLS / DASH: the segment there), so the picture comes up at the place and nothing is seeked afterwards
            startMs = startSec > 0 && startSec <= 7 * 86400.0 ? (long) (startSec * 1000) : 0;
            // an address no source can be made for (rtsp://, Smooth Streaming's /Manifest): Media3 throws here, in this call, which
            // ended the app. It is a stream that can't be played like any other: the next one, or the list
            MediaSource src;
            try { src = source(mb.build(), fileRate); }
            catch (RuntimeException e) {
                xlog("no source for this address: " + e);
                hasError = true; startMs = 0;   // (first: stop() below calls the listeners)
                player.stop(); player.clearMediaItems();
                fail("Codec: this kind of stream is not supported");
                return;
            }
            player.setMediaSource(src, startMs > 0 ? startMs : C.TIME_UNSET);
            // a fade left from the last video (a preview's sound coming up or going, frozen while the app was away) must
            // not carry on over this one: it held a film silent for seconds
            if (volAnim != null) { volAnim.cancel(); volAnim = null; }
            player.setVolume(1f);
            player.setPlaybackParameters(new androidx.media3.common.PlaybackParameters(rate));   // the speed chosen for this film (another source keeps it)
            player.prepare(); player.setPlayWhenReady(true);
            diag.loaded();
            refresh();
        });
    }
    public static void unload() { ui.post(() -> { seekWd.end(); if (volAnim != null) { volAnim.cancel(); volAnim = null; } if (player != null) { player.stop(); player.clearMediaItems(); } clip.setVisibility(View.INVISIBLE); subs.setCues(new ArrayList<>()); keepOn(false); everReady = firstFrame = false; ui.removeCallbacks(restoreLater); ui.postDelayed(restoreLater, 3000); refresh(); }); }
    static volatile float rate = 1;   // the app sets 1 when a film opens or closes
    public static void setRate(final float r) { rate = r; ui.post(() -> { if (player != null) player.setPlaybackParameters(new androidx.media3.common.PlaybackParameters(r)); }); }
    public static void play() { ui.post(() -> { if (player != null) player.play(); }); }
    // on the main thread: another app has the sound for a moment, the film goes on by itself when it is given back
    static boolean held() { return player != null && player.getPlaybackSuppressionReason() != Player.PLAYBACK_SUPPRESSION_REASON_NONE; }
    public static void pause() { ui.post(() -> { if (player != null) player.pause(); }); }
    public static void seek(double sec, boolean userInitiated) { ui.post(() -> { if (player != null) {
        if (userInitiated) startMs = 0;
        seekWd.end(); stallEnd("ended by a seek");   // (the seek's own wait is watched from here)
        int seq = seekWd.begin((long) (sec * 1000), userInitiated && !playerPreview);
        xlog("seek#" + seq + " to " + sec(seekWd.targetMs) + " from " + where(player) + " " + mem());
        AtomicInteger baseline = new AtomicInteger(-1);
        // a film whose seek stopped the clock once (#43) is reopened at the place instead: new decoders and sound output
        boolean hard = seekWd.hardSeeks && seekWd.monitor;
        if (hard) { xlog("seek#" + seq + " reopens the item"); player.stop(); }
        seeking = true; player.seekTo(seekWd.targetMs);
        if (hard) player.prepare();
        player.createMessage((type, payload) -> baseline.set(frames.get())).send();
        seekWd.check(seq, 1500, baseline); seekWd.check(seq, 5000, baseline);
        if (seekWd.monitor) { seekWd.start(seq, baseline, true); seekWd.watchClock(seq); }
        refresh(); } }); }
    public static void setVolume(int pct, int easeMs) {
        ui.post(() -> {
            if (player == null) return; if (volAnim != null) volAnim.cancel();
            float to = Math.max(0, Math.min(100, pct)) / 100f;
            if (easeMs <= 0) { player.setVolume(to); return; }
            volAnim = ValueAnimator.ofFloat(player.getVolume(), to); volAnim.setDuration(easeMs);
            volAnim.addUpdateListener(a -> { if (player != null) player.setVolume((float) a.getAnimatedValue()); }); volAnim.start();
        });
    }
    public static void setWindow(float x, float y, float w, float h) { ui.post(() -> { win = new float[] { x, y, w, h }; crop = null; place(); }); }
    public static boolean setCrop(float sx, float sy, float sw, float sh, float dx, float dy, float dw, float dh) {
        ui.post(() -> { crop = new float[] { sx, sy, sw, sh, dx, dy, dw, dh }; place(); }); return true; }
    public static void selectAudio(int idx) { ui.post(() -> { audioOff = false; select(C.TRACK_TYPE_AUDIO, audioMap, idx); }); }   // another track chosen: tried again
    public static void selectText(int idx) { ui.post(() -> { textSel = idx; if (idx < 0) { if (player != null) player.setTrackSelectionParameters(player.getTrackSelectionParameters().buildUpon().setTrackTypeDisabled(C.TRACK_TYPE_TEXT, true).build()); subs.setCues(new ArrayList<>()); } else select(C.TRACK_TYPE_TEXT, textMap, idx); }); }
    public static String tracks(int kind) { synchronized (SbPlayer.class) { return kind == 0 ? audioList : textList; } }
    public static String error() { synchronized (SbPlayer.class) { return err; } }
    public static String hdr() { synchronized (SbPlayer.class) { return hdr; } }
    public static int poll(double[] out) { synchronized (SbPlayer.class) { System.arraycopy(snap, 0, out, 0, snap.length); int f = flags; flags = 0; return f; } }

    // a start place past the end of what was loaded (another file's saved place) is no place in this one: the start.
    // Pending until the length is known (it can come after the first ready); decided at the latest when the end is reached
    static void checkStart() {
        if (startMs <= 0 || player == null) return;
        long d = player.getDuration();
        if (d == C.TIME_UNSET && player.getPlaybackState() != Player.STATE_ENDED) return;
        long at = startMs; startMs = 0;
        if (d == C.TIME_UNSET || at >= d) { Log.w(TAG, "player: start place " + at + " ms is past the end: from the start"); startRejected = true; player.seekTo(0); }
    }

    // the track groups in the file's order: Media3 lists them by renderer, so a sound the app's FFmpeg decoder plays (a second
    // audio renderer) would come after the others, and the app matches its tracks to the file's own list by position
    // (kept until Media3's own lists change: refresh() asks every 50 ms; main thread only)
    static Tracks groupsOf; static TrackGroupArray groupsSrc; static List<Tracks.Group> groupsSorted;
    @SuppressWarnings("deprecation")
    static List<Tracks.Group> groups(Tracks t) {
        if (player == null) return t.getGroups();
        TrackGroupArray src = player.getCurrentTrackGroups();
        if (t == groupsOf && src == groupsSrc) return groupsSorted;
        List<Tracks.Group> l = new ArrayList<>(t.getGroups());
        java.util.Collections.sort(l, (x, y) -> Integer.compare(groupAt(src, x), groupAt(src, y)));   // (stable)
        groupsOf = t; groupsSrc = src; groupsSorted = l;
        return l;
    }
    static int groupAt(TrackGroupArray src, Tracks.Group g) { int i = src.indexOf(g.getMediaTrackGroup()); return i < 0 ? Integer.MAX_VALUE : i; }

    static void select(int type, List<int[]> map, int idx) {
        if (player == null || idx < 0 || idx >= map.size()) return;
        int[] gt = map.get(idx); Tracks t = player.getCurrentTracks(); int gi = 0;
        for (Tracks.Group g : groups(t)) { if (g.getType() != type) continue;
            if (gi++ == gt[0]) { player.setTrackSelectionParameters(player.getTrackSelectionParameters().buildUpon()
                    .setTrackTypeDisabled(type, false).setOverrideForType(new TrackSelectionOverride(g.getMediaTrackGroup(), gt[1])).build()); return; } }
    }

    // ---- the snapshot ----
    // the snapshot is refreshed every 50 ms while media is loaded; refresh() starts this again as soon as there is some (every
    // load and every player event end in it), and it stops by itself when nothing is loaded, so an idle app does not wake 20 times a second
    static boolean ticking;   // on the main thread
    static final Runnable tick = new Runnable() { @Override public void run() { ticking = false; refresh(); } };
    static void refresh() {
        double st = 0, t = 0, dur = 0, buf = 0; boolean media = false; double audioBad = 0, audioCur = -1; boolean live = firstFrame, asIs = false;
        if (player != null) {
            int s = player.getPlaybackState(); media = s != Player.STATE_IDLE;
            if (hasError) st = 6;
            else if (s == Player.STATE_IDLE) st = 0;
            else if (s == Player.STATE_BUFFERING) st = everReady ? 4 : 1;
            // (another app has the sound for a moment, a call or an assistant: the film stands still and goes on by itself. Said as
            // playing, it looked like a stream that has stopped coming)
            else if (s == Player.STATE_READY) st = player.getPlayWhenReady() && !held() ? 2 : 3;
            else if (s == Player.STATE_ENDED) st = 5;
            t = Math.max(0, player.getCurrentPosition() / 1000.0);
            long d = player.getDuration(); dur = d == C.TIME_UNSET || d <= 0 ? 0 : d / 1000.0;
            buf = player.getBufferedPosition() / 1000.0;
            int ai = 0; boolean anyAudio = false, audioOn = false, audioOk = true, anyVideo = false;
            for (Tracks.Group g : groups(player.getCurrentTracks())) {
                if (g.getType() == C.TRACK_TYPE_VIDEO) anyVideo = true;
                if (g.getType() != C.TRACK_TYPE_AUDIO) continue;
                for (int i = 0; i < g.length; i++) { anyAudio = true;
                    if (g.isTrackSelected(i)) { audioCur = ai; audioOn = true; audioOk = g.isTrackSupported(i); } ai++; } }
            if ((everReady && anyAudio && (!audioOn || !audioOk)) || audioOff) audioBad = 1;
            if (everReady && audioOn && audioOk && !anyVideo) live = true;   // a radio channel: sound is all there is, no picture to wait for
            asIs = audioOn && outPassthrough && outLoad == loadId;           // (the TV or receiver decodes the sound: it plays at normal speed only)
            stallWatch(player);
        }
        synchronized (SbPlayer.class) {
            snap[0] = st; snap[1] = t; snap[2] = dur; snap[3] = buf; snap[4] = vw; snap[5] = vh; snap[6] = fps;
            snap[7] = live ? 1 : 0; snap[8] = media ? 1 : 0; snap[9] = seeking ? 1 : 0; snap[10] = audioBad; snap[11] = audioCur; snap[12] = loadId; snap[13] = startRejected ? 1 : 0; snap[14] = asIs ? 1 : 0;
        }
        if (media && !ticking) { ticking = true; ui.postDelayed(tick, 50); }
    }
    static String codec(String mime) {
        if (mime == null) return "";
        switch (mime) {
            case MimeTypes.AUDIO_AC3: return "ac3"; case MimeTypes.AUDIO_E_AC3: case MimeTypes.AUDIO_E_AC3_JOC: return "eac3";
            case MimeTypes.AUDIO_DTS: case MimeTypes.AUDIO_DTS_HD: case MimeTypes.AUDIO_DTS_EXPRESS: case MimeTypes.AUDIO_DTS_X: return "dts";
            case MimeTypes.AUDIO_TRUEHD: return "truehd"; case MimeTypes.AUDIO_AAC: return "aac"; case MimeTypes.AUDIO_OPUS: return "opus";
            case MimeTypes.AUDIO_FLAC: return "flac"; case MimeTypes.AUDIO_MPEG: return "mp3"; case MimeTypes.AUDIO_VORBIS: return "vorbis";
            case MimeTypes.TEXT_SSA: return "ass"; case MimeTypes.APPLICATION_SUBRIP: return "srt"; case MimeTypes.TEXT_VTT: return "webvtt";
            case MimeTypes.APPLICATION_PGS: return "pgs"; case MimeTypes.APPLICATION_VOBSUB: return "vobsub";
            default: int k = mime.indexOf('/'); return k >= 0 ? mime.substring(k + 1) : mime;
        }
    }
    static String clean(String s) { return s == null ? "" : s.replace('\t', ' ').replace('\n', ' '); }
    static void tracksChanged(Tracks t) {
        StringBuilder a = new StringBuilder(), x = new StringBuilder(); audioMap.clear(); textMap.clear();
        int ga = 0, gx = 0; String h = "";
        for (Tracks.Group g : groups(t)) {
            TrackGroup mg = g.getMediaTrackGroup();
            if (g.getType() == C.TRACK_TYPE_VIDEO) {
                for (int i = 0; i < g.length; i++) if (g.isTrackSelected(i)) { Format f = g.getTrackFormat(i);
                    float r = f.frameRate > 0 ? f.frameRate : fileRate != null ? fileRate.fps : 0;
                    if (r > 0) { meter = null; fps = r; matchMode(r); }
                    ColorInfo ci = f.colorInfo;
                    if (MimeTypes.VIDEO_DOLBY_VISION.equals(f.sampleMimeType)) h = SbVideo.baseLayerOnly(ctx, f) ? "HDR10" : "DolbyVision";
                    else if (ci != null && ci.colorTransfer == C.COLOR_TRANSFER_ST2084) h = "HDR10";
                    else if (ci != null && ci.colorTransfer == C.COLOR_TRANSFER_HLG) h = "HLG";
                    else h = "none"; }
            } else if (g.getType() == C.TRACK_TYPE_AUDIO || g.getType() == C.TRACK_TYPE_TEXT) {
                boolean au = g.getType() == C.TRACK_TYPE_AUDIO; List<int[]> map = au ? audioMap : textMap; StringBuilder sb = au ? a : x;
                for (int i = 0; i < g.length; i++) { Format f = g.getTrackFormat(i);
                    int idx = map.size(); map.add(new int[] { au ? ga : gx, i });
                    String name = f.label != null ? f.label : f.language != null ? f.language : "";
                    sb.append(idx).append('\t').append(clean(f.language)).append('\t').append(clean(name)).append('\t').append(clean(codec(f.sampleMimeType)))
                      .append('\t').append((f.selectionFlags & C.SELECTION_FLAG_FORCED) != 0 ? 1 : 0).append('\t').append(Math.max(0, f.channelCount)).append('\n'); }
                if (au) ga++; else gx++;
            }
        }
        synchronized (SbPlayer.class) { audioList = a.toString(); textList = x.toString(); flags |= 1; if (!h.equals(hdr)) { hdr = h; flags |= 4; } }
        refresh();
    }

    /* the clip at the window (or the crop's destination); the picture inside it fitted to its shape, or scaled so
       the crop's source part fills the destination */
    static void place() {
        if (clip == null || box == null) return;
        int W = box.getWidth(), H = box.getHeight(); if (W <= 0 || H <= 0) return;
        // the box's own child area is the 16:9 rectangle: use the holder's size
        View holder = (View) clip.getParent(); if (holder != null && holder.getWidth() > 0) { W = holder.getWidth(); H = holder.getHeight(); }
        int cx, cy, cw, ch, sx, sy, sw, sh;
        if (crop != null && vw > 0 && vh > 0) {
            cx = Math.round(crop[4] * W); cy = Math.round(crop[5] * H); cw = Math.round(crop[6] * W); ch = Math.round(crop[7] * H);
            sw = Math.round(cw / crop[2]); sh = Math.round(ch / crop[3]); sx = -Math.round(crop[0] * sw); sy = -Math.round(crop[1] * sh);
        } else {
            cx = Math.round(win[0] * W); cy = Math.round(win[1] * H); cw = Math.round(win[2] * W); ch = Math.round(win[3] * H);
            sw = cw; sh = ch; sx = 0; sy = 0;
            if (vw > 0 && vh > 0 && cw > 0 && ch > 0) { double ar = (double) vw / vh;
                if ((double) cw / ch > ar) { sw = (int) Math.round(ch * ar); sx = (cw - sw) / 2; } else { sh = (int) Math.round(cw / ar); sy = (ch - sh) / 2; } }
        }
        FrameLayout.LayoutParams lc = (FrameLayout.LayoutParams) clip.getLayoutParams();
        if (lc.leftMargin != cx || lc.topMargin != cy || lc.width != cw || lc.height != ch) { lc.leftMargin = cx; lc.topMargin = cy; lc.width = Math.max(1, cw); lc.height = Math.max(1, ch); clip.setLayoutParams(lc); }
        FrameLayout.LayoutParams ls = (FrameLayout.LayoutParams) surface.getLayoutParams();
        if (ls.leftMargin != sx || ls.topMargin != sy || ls.width != sw || ls.height != sh) { ls.leftMargin = sx; ls.topMargin = sy; ls.width = Math.max(1, sw); ls.height = Math.max(1, sh); surface.setLayoutParams(ls); }
        SbPip.moved();
    }
}

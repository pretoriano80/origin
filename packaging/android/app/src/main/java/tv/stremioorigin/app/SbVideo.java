package tv.stremioorigin.app;

import android.content.Context;
import android.hardware.display.DisplayManager;
import android.media.MediaCodecInfo.CodecProfileLevel;
import android.media.MediaFormat;
import android.net.Uri;
import android.os.Handler;
import android.os.SystemClock;
import android.view.Display;
import android.view.SurfaceHolder;
import android.view.SurfaceView;

import androidx.annotation.NonNull;
import androidx.annotation.Nullable;
import androidx.media3.common.C;
import androidx.media3.common.ColorInfo;
import androidx.media3.common.Format;
import androidx.media3.common.MimeTypes;
import androidx.media3.common.ParserException;
import androidx.media3.common.Tracks;
import androidx.media3.common.audio.AudioProcessor;
import androidx.media3.common.audio.BaseAudioProcessor;
import androidx.media3.common.util.Util;
import androidx.media3.exoplayer.DecoderCounters;
import androidx.media3.exoplayer.DecoderReuseEvaluation;
import androidx.media3.exoplayer.DefaultRenderersFactory;
import androidx.media3.exoplayer.ExoPlayer;
import androidx.media3.exoplayer.Renderer;
import androidx.media3.decoder.ffmpeg.FfmpegAudioRenderer;
import androidx.media3.exoplayer.analytics.AnalyticsListener;
import androidx.media3.exoplayer.audio.AudioRendererEventListener;
import androidx.media3.exoplayer.audio.AudioSink;
import androidx.media3.exoplayer.audio.DefaultAudioSink;
import androidx.media3.exoplayer.audio.ForwardingAudioSink;
import androidx.media3.exoplayer.mediacodec.MediaCodecInfo;
import androidx.media3.exoplayer.mediacodec.MediaCodecSelector;
import androidx.media3.exoplayer.mediacodec.MediaCodecUtil;
import androidx.media3.exoplayer.video.MediaCodecVideoRenderer;
import androidx.media3.exoplayer.video.VideoRendererEventListener;
import androidx.media3.extractor.DefaultExtractorsFactory;
import androidx.media3.extractor.Extractor;
import androidx.media3.extractor.ExtractorsFactory;
import androidx.media3.extractor.mkv.MatroskaExtractor;
import androidx.media3.extractor.text.DefaultSubtitleParserFactory;
import androidx.media3.extractor.text.SubtitleParser;

import java.nio.ByteBuffer;
import java.util.ArrayList;
import java.util.List;
import java.util.Locale;
import java.util.Map;

/* SbPlayer's renderers: Media3's own, with the one Dolby Vision fallback Media3 lacks. A Dolby Vision profile 7 film (the
   Blu-ray remuxes: an HDR10 HEVC base layer, plus an enhancement layer an HEVC decoder skips) found no decoder on a device
   without a Dolby Vision one (Media3 falls back to HEVC for profiles 4 and 8 only), so its video track was left out and
   the sound played on with no picture. Its base layer now plays on the HEVC decoder, as an HDR10 film: wherever there is
   no Dolby Vision decoder, and on a display without Dolby Vision (as Media3 does for profile 8), so a box's Dolby Vision
   decoder isn't asked for a picture the screen can't show. Profile 5 has no such base (its colours need Dolby Vision):
   it is left as Media3 has it. */
@androidx.annotation.OptIn(markerClass = androidx.media3.common.util.UnstableApi.class)
final class SbVideo {
    private SbVideo() {}

    static final class Renderers extends DefaultRenderersFactory {
        Renderers(Context c) { super(c); }
        @Override protected void buildVideoRenderers(@NonNull Context c, int mode, @NonNull MediaCodecSelector sel, boolean fallback, @NonNull Handler h,
                                                     @NonNull VideoRendererEventListener l, long joinMs, @NonNull ArrayList<Renderer> out) {
            int from = out.size();
            super.buildVideoRenderers(c, mode, sel, fallback, h, l, joinMs, out);
            for (int i = from; i < out.size(); i++)
                if (out.get(i).getClass() == MediaCodecVideoRenderer.class)
                    out.set(i, new Video(c, getCodecAdapterFactory(), sel, joinMs, fallback, h, l, MAX_DROPPED_VIDEO_FRAME_COUNT_TO_NOTIFY));
        }
        boolean floatOut, trackParams;   // (as Media3 made the first sink: the FFmpeg renderer's is made the same way)
        // (as Media3's own, with the stereo mix: SbVideo.Stereo)
        @Nullable @Override protected AudioSink buildAudioSink(@NonNull Context c, boolean floatOut, boolean trackParams) {
            this.floatOut = floatOut; this.trackParams = trackParams;
            return new Sound(new DefaultAudioSink.Builder(c).setEnableFloatOutput(floatOut).setEnableAudioTrackPlaybackParams(trackParams)
                .setAudioProcessors(new AudioProcessor[] { new Stereo() }).build());
        }
        // the app's FFmpeg audio decoder (AC-3, E-AC-3, DTS, TrueHD...) after the device's own renderer, for a sound no decoder
        // of the device's takes (#373: a MediaTek TV whose Dolby decoder apps can't use). With a sink of its own: a renderer
        // takes over its sink's listener, and on a shared one the device renderer would miss the sink's position jumps
        // (androidx/media#2258). Media3's own extension loading stays off (no reflection for R8 to keep). That sink is made
        // without a Context: it only ever gets PCM, so it needs no watch on the TV's sound formats, and with a Context it
        // registers one at its first format question that only its release() takes back, which 1.5.0's FFmpeg renderer
        // never calls (a receiver left behind by every player)
        @SuppressWarnings("deprecation")
        @Override protected void buildAudioRenderers(@NonNull Context c, int mode, @NonNull MediaCodecSelector sel, boolean fallback, @NonNull AudioSink sink,
                                                     @NonNull Handler h, @NonNull AudioRendererEventListener l, @NonNull ArrayList<Renderer> out) {
            super.buildAudioRenderers(c, EXTENSION_RENDERER_MODE_OFF, stereoSelector(sel), fallback, sink, h, l, out);
            out.add(new FfmpegAudioRenderer(h, l, new Sound(new DefaultAudioSink.Builder().setEnableFloatOutput(floatOut)
                .setEnableAudioTrackPlaybackParams(trackParams).setAudioProcessors(new AudioProcessor[] { new Stereo() }).build())));
        }
    }

    /* Stereo sound (#507): the device's own Dolby, DTS and TrueHD decoders are passed over for the app's FFmpeg one. On
       boxes such as Amlogic ones those "decoders" may hand the sound system the bitstream again (or two channels of
       it) for the box to send on as surround, so the mix to two channels here never saw more than two channels. The
       device's AAC, Opus and other decoders stay: their output is real PCM */
    static MediaCodecSelector stereoSelector(MediaCodecSelector sel) {
        return (mime, secure, tunneling) -> SbPlayer.stereo && surround(mime) && SbPlayer.ffmpegDecodes(mime)
            ? java.util.Collections.emptyList() : sel.getDecoderInfos(mime, secure, tunneling);
    }
    static boolean surround(String m) {
        return SbPlayer.dolby(m) || MimeTypes.AUDIO_DTS.equals(m) || MimeTypes.AUDIO_DTS_HD.equals(m) || MimeTypes.AUDIO_DTS_EXPRESS.equals(m)
            || MimeTypes.AUDIO_TRUEHD.equals(m);
    }

    /* #373: once SbPlayer.passthroughOff is set, a format this device has a decoder for is answered as one the sink can't take
       as it is, so Media3 decodes it here instead of passing it to the TV (in 1.5.0 that choice is made only through
       supportsFormat; getFormatSupport is asked about PCM float). A format with no decoder here still passes through.
       Stereo sound (#490) answers so for every compressed format a decoder here takes, not only Dolby. */
    static final class Sound extends ForwardingAudioSink {
        long firstUs = C.TIME_UNSET;   // the frozen-sound test: the first sound since the sink was flushed
        Sound(AudioSink s) { super(s); }
        @Override public boolean supportsFormat(@NonNull Format f) { return !SbPlayer.decodeHere(f) && super.supportsFormat(f); }
        @Override public int getFormatSupport(@NonNull Format f) { return SbPlayer.decodeHere(f) ? SINK_FORMAT_UNSUPPORTED : super.getFormatSupport(f); }
        // dev builds with SB_TEST_FROZEN_SOUND: acts like that TV until the switch. After 2 s of sound the sink takes no more,
        // so its clock stops where the sound written ends: READY, playing, the position still
        @Override public boolean handleBuffer(@NonNull ByteBuffer b, long us, int n) throws InitializationException, WriteException {
            if (SbPlayer.testFrozenSound && !SbPlayer.passthroughOff) {
                if (firstUs == C.TIME_UNSET) firstUs = us;
                else if (us - firstUs > 2_000_000) return false;
            }
            return super.handleBuffer(b, us, n);
        }
        @Override public void flush() { firstUs = C.TIME_UNSET; super.flush(); }
        @Override public void reset() { firstUs = C.TIME_UNSET; super.reset(); }
    }

    /* #490: Stereo sound (SbPlayer.stereo) mixes decoded sound of more than two channels down to two, for a box that plays
       nothing above 2.0. Media3 1.5.0's ChannelMixingMatrix has a default for 1 <-> 2 channels only, so the mix is ITU-R
       BS.775's: the centre and each surround at -3 dB on its side, the LFE left out. Not scaled down: a mix whose parts
       add up to 1 on each side can't clip, but plays some 8 dB quieter than a film's own stereo. As on Windows (video_win.c),
       the plain mix goes through a peak limiter instead: loud scenes are held at -0.5 dBFS (the gain drops at once on a
       peak and comes back over about 50 ms), the rest keeps its full level. Asked as each sound output is made; inactive
       with the setting off, at 2 channels or fewer, or for PCM that isn't 16-bit (the sink hands its processors 16-bit:
       the app leaves Media3's float output off, which would skip them) */
    static final class Stereo extends BaseAudioProcessor {
        static final float LIMIT = 0.944f * 32767f;
        // the input's channels in Android's order (FL FR FC LFE BL BR SL SR; 7 is 6.1, its back centre last): to L, to R
        static final float[][] MIX = mix(0.7071f, 0.7071f);
        // Clearer voices: the centre 4.5 dB up, the surrounds 3 dB down
        static final float[][] VOICES = mix(1.189f, 0.5f);
        static float[][] mix(float C, float H) {   // the centre's part, a surround's
            float[][] MIX = new float[9][];
            MIX[3] = new float[] { 1, 0, 0, 1, C, C };
            MIX[4] = new float[] { 1, 0, 0, 1, H, 0, 0, H };                                  // quad: FL FR BL BR
            MIX[5] = new float[] { 1, 0, 0, 1, C, C, H, 0, 0, H };                            // 5.0
            MIX[6] = new float[] { 1, 0, 0, 1, C, C, 0, 0, H, 0, 0, H };                      // 5.1
            MIX[7] = new float[] { 1, 0, 0, 1, C, C, 0, 0, H, 0, 0, H, H / 2, H / 2 };        // 6.1
            MIX[8] = new float[] { 1, 0, 0, 1, C, C, 0, 0, H, 0, 0, H, H, 0, 0, H };          // 7.1
            return MIX;
        }
        float gain = 1, release;   // the limiter's gain, and its step back towards 1 per frame
        @NonNull @Override protected AudioFormat onConfigure(@NonNull AudioFormat in) {
            int n = in.channelCount;
            if (!SbPlayer.stereo || n <= 2) return AudioFormat.NOT_SET;
            if (n >= MIX.length || in.encoding != C.ENCODING_PCM_16BIT) {   // (said in the log: a box that still sends surround)
                SbPlayer.xlog("stereo mix: not done for " + n + " ch, encoding " + in.encoding);
                return AudioFormat.NOT_SET;
            }
            SbPlayer.xlog("stereo mix: " + n + " ch -> 2 ch, " + in.sampleRate + " Hz, peaks limited");
            return new AudioFormat(in.sampleRate, 2, C.ENCODING_PCM_16BIT);
        }
        // (the format in use: a new one is only configured, not yet in use, while the last drains)
        @Override public void queueInput(@NonNull ByteBuffer b) {
            int n = inputAudioFormat.channelCount, frames = b.remaining() / inputAudioFormat.bytesPerFrame;
            float[] m = (SbPlayer.voices ? VOICES : MIX)[n];
            ByteBuffer out = replaceOutputBuffer(frames * outputAudioFormat.bytesPerFrame);
            for (int f = 0; f < frames; f++) {
                float l = 0, r = 0;
                for (int c = 0; c < n; c++) { float v = b.getShort(); l += v * m[2 * c]; r += v * m[2 * c + 1]; }
                float peak = Math.max(Math.abs(l), Math.abs(r));
                gain += (1 - gain) * release;
                if (peak * gain > LIMIT) gain = LIMIT / peak;
                out.putShort((short) Math.round(l * gain));
                out.putShort((short) Math.round(r * gain));
            }
            out.flip();
        }
        @Override protected void onFlush() {
            gain = 1;
            release = outputAudioFormat.sampleRate > 0 ? (float) (1 - Math.exp(-1.0 / (0.05 * outputAudioFormat.sampleRate))) : 0;
        }
        @Override protected void onReset() { gain = 1; }
    }

    static final class Video extends MediaCodecVideoRenderer {
        final Context ctx;
        Video(Context c, androidx.media3.exoplayer.mediacodec.MediaCodecAdapter.Factory af, MediaCodecSelector sel, long joinMs, boolean fallback, Handler h,
              VideoRendererEventListener l, int maxDropped) {
            super(c, af, sel, joinMs, fallback, h, l, maxDropped);
            ctx = c;
        }
        @Override protected int supportsFormat(@NonNull MediaCodecSelector sel, @NonNull Format f) throws MediaCodecUtil.DecoderQueryException {
            Format b = baseLayer(sel, f);
            return super.supportsFormat(sel, b != null ? b : f);
        }
        @NonNull @Override protected List<MediaCodecInfo> getDecoderInfos(@NonNull MediaCodecSelector sel, @NonNull Format f, boolean secure)
            throws MediaCodecUtil.DecoderQueryException {
            Format b = baseLayer(sel, f);
            if (b != null) SbPlayer.xlog("Dolby Vision profile 7 (" + f.codecs + "): its HDR10 base layer plays on the HEVC decoder");
            else if (profile7(f) && felDriver()) SbPlayer.xlog("Dolby Vision profile 7 (" + f.codecs + "): this box has the FEL driver, both layers go to the Dolby Vision decoder");
            return super.getDecoderInfos(sel, b != null ? b : f, secure);
        }
        // the configuration keeps the input's Dolby Vision profile number, which an HEVC decoder doesn't know: its own
        @NonNull @Override protected MediaFormat getMediaFormat(@NonNull Format f, @NonNull String codecMime, @NonNull CodecMaxValues max, float fps,
                                                                boolean noPostProcess, int tunnelSession) {
            MediaFormat m = super.getMediaFormat(f, codecMime, max, fps, noPostProcess, tunnelSession);
            if (profile7(f) && MimeTypes.VIDEO_H265.equals(codecMime)) m.setInteger(MediaFormat.KEY_PROFILE, CodecProfileLevel.HEVCProfileMain10);
            return m;
        }
        Format baseLayer(MediaCodecSelector sel, Format f) throws MediaCodecUtil.DecoderQueryException {
            return SbVideo.baseLayer(ctx, sel, f);
        }
    }

    /* the format to look decoders up with: the HEVC base layer of a profile 7 film, when that is what plays; else null */
    static Format baseLayer(Context c, MediaCodecSelector sel, Format f) throws MediaCodecUtil.DecoderQueryException {
        if (!profile7(f)) return null;
        if ((displayDv(c) || felDriver()) && !sel.getDecoderInfos(MimeTypes.VIDEO_DOLBY_VISION, false, false).isEmpty()) return null;
        return f.buildUpon().setSampleMimeType(MimeTypes.VIDEO_H265).setCodecs(null).build();
    }
    // a Dolby Vision film shown as its HDR10 base layer (what the app tells the user and the log)
    static boolean baseLayerOnly(Context c, Format f) {
        try { return baseLayer(c, MediaCodecSelector.DEFAULT, f) != null; } catch (MediaCodecUtil.DecoderQueryException e) { return false; }
    }

    /* ---- the picture, in the app log ("[exo]" lines): what video came, on which decoder, when its first frame showed, what
       its surface did, and why there is none ----
       Sound with no picture said nothing before: Media3 leaves out a video track no decoder takes and plays the sound alone,
       with no error, and a decoder that takes the stream but gives no frames is just as silent. Now the first is an error
       the app shows ("Codec: ..."), so another source can be chosen or the next one is tried, and so is the second once the
       sound has run 12 s with no frame. One per player, on the main thread (Media3 calls its listeners there). */
    static final class Diag implements AnalyticsListener {
        static final int NO_PICTURE_MS = 12000;
        DecoderCounters vc;
        String vdec = "";
        int load = -1, playingMs;
        long loadAt;
        boolean told;
        // SbPlayer.load: a new film (or source) on this player
        void loaded() {
            load = SbPlayer.loadId; loadAt = SystemClock.elapsedRealtime(); playingMs = 0; told = false; vdec = "";
            SbPlayer.ui.removeCallbacks(check); SbPlayer.ui.postDelayed(check, 1000);
        }
        final Runnable check = new Runnable() { @Override public void run() {
            ExoPlayer p = SbPlayer.player;
            if (p == null || SbPlayer.loadId != load || SbPlayer.hasError || SbPlayer.firstFrame || SystemClock.elapsedRealtime() - loadAt > 120000) return;
            if (p.isPlaying() && videoChosen(p.getCurrentTracks())) {
                playingMs += 1000;
                if (playingMs == 4000) xlog("no picture after 4 s of sound: " + counters());
                if (playingMs >= NO_PICTURE_MS) {
                    // (Media3 plays the sound before a first frame only with no surface to show it on, or a decoder that gives nothing)
                    boolean surface = SbPlayer.surface != null && SbPlayer.surface.getHolder().getSurface().isValid();
                    xlog("no picture after " + NO_PICTURE_MS / 1000 + " s of sound: " + counters() + (surface ? "" : ", no video surface"));
                    SbPlayer.fail(surface ? "Codec: the video decoder " + vdec + " gave no picture" : "The picture had no surface to show on");
                    return;
                }
            }
            SbPlayer.ui.postDelayed(this, 1000);
        } };
        String counters() {
            if (vc == null) return "no video decoder enabled";
            vc.ensureUpdated();
            return "decoder " + (vdec.isEmpty() ? "none" : vdec) + ", inits " + vc.decoderInitCount + ", in " + vc.queuedInputBufferCount + ", shown "
                + vc.renderedOutputBufferCount + ", skipped " + vc.skippedOutputBufferCount + ", dropped " + vc.droppedBufferCount;
        }
        @Override public void onVideoEnabled(@NonNull EventTime t, @NonNull DecoderCounters c) { vc = c; }
        @Override public void onVideoDecoderInitialized(@NonNull EventTime t, @NonNull String name, long at, long initMs) { vdec = name; }
        @Override public void onVideoInputFormatChanged(@NonNull EventTime t, @NonNull Format f, @Nullable DecoderReuseEvaluation r) {
            xlog("video in " + describe(f)); }
        @Override public void onRenderedFirstFrame(@NonNull EventTime t, @NonNull Object output, long ms) {
            if (!told) { told = true; xlog("first frame on " + vdec + " " + (SystemClock.elapsedRealtime() - loadAt) + " ms after the load"); } }
        @Override public void onTracksChanged(@NonNull EventTime t, @NonNull Tracks tr) {
            // a video track Media3 left out (no decoder here takes it) while the sound plays on: an error, with what the video is
            Format left = null;
            for (Tracks.Group g : tr.getGroups()) {
                if (g.getType() != C.TRACK_TYPE_VIDEO) continue;
                if (g.isSelected()) return;
                for (int i = 0; i < g.length; i++) {
                    Format f = g.getTrackFormat(i);
                    xlog("video track " + i + " not chosen: " + describe(f) + ", " + Util.getFormatSupportString(g.getTrackSupport(i)));
                    if (left == null) left = f;
                }
            }
            if (left == null || SbPlayer.hasError) return;
            SbPlayer.fail("Codec: no decoder here plays this video (" + left.sampleMimeType + (left.codecs != null ? " " + left.codecs : "") + ")");
        }
        static boolean videoChosen(Tracks tr) {
            for (Tracks.Group g : tr.getGroups()) if (g.getType() == C.TRACK_TYPE_VIDEO && g.isSelected()) return true;
            return false;
        }
        static void xlog(String s) { SbPlayer.xlog(s); }
    }
    // "video/hevc hvc1.2.4.L153 3840x2160 23.976 fps, bt2020 pq limited 10-bit"
    static String describe(Format f) {
        StringBuilder b = new StringBuilder(String.valueOf(f.sampleMimeType));
        if (f.codecs != null) b.append(' ').append(f.codecs);
        b.append(' ').append(f.width).append('x').append(f.height);
        if (f.frameRate > 0) b.append(String.format(Locale.US, " %.3f fps", f.frameRate));
        if (f.bitrate > 0) b.append(' ').append(f.bitrate / 1000).append(" kbps");
        ColorInfo ci = f.colorInfo;
        if (ci != null) b.append(", ").append(ci.toLogString());
        return b.toString();
    }
    /* Media3's readers, with the one thing its Matroska reader keeps to itself: how long a frame of the video lasts
       (DefaultDuration), so the film's rate, for "Match the film's frame rate". It is told here and not in the track's
       format: there it would also decide which decoder takes the film. One per load; fps is set before the tracks are known */
    static final class FileRate implements ExtractorsFactory {
        private final DefaultExtractorsFactory own = new DefaultExtractorsFactory();
        private SubtitleParser.Factory subs = new DefaultSubtitleParserFactory();
        private boolean transcode = true;
        volatile float fps;
        @Override @NonNull public ExtractorsFactory setSubtitleParserFactory(@NonNull SubtitleParser.Factory f) { subs = f; own.setSubtitleParserFactory(f); return this; }
        @SuppressWarnings("deprecation")
        @Override @NonNull public ExtractorsFactory experimentalSetTextTrackTranscodingEnabled(boolean on) { transcode = on; own.experimentalSetTextTrackTranscodingEnabled(on); return this; }
        @Override @NonNull public Extractor[] createExtractors() { return mkv(own.createExtractors()); }
        @Override @NonNull public Extractor[] createExtractors(@NonNull Uri u, @NonNull Map<String, List<String>> h) { return mkv(own.createExtractors(u, h)); }
        private Extractor[] mkv(Extractor[] all) {
            for (int i = 0; i < all.length; i++)
                if (all[i].getClass() == MatroskaExtractor.class) all[i] = new Mkv(subs, transcode ? 0 : MatroskaExtractor.FLAG_EMIT_RAW_SUBTITLE_DATA);
            return all;
        }
        final class Mkv extends MatroskaExtractor {
            static final int TRACK = 0xAE, TYPE = 0x83, DURATION = 0x23E383, VIDEO = 1;
            long type, frameNs;
            Mkv(SubtitleParser.Factory f, int flags) { super(f, flags); }
            @Override protected void startMasterElement(int id, long at, long size) throws ParserException {
                if (id == TRACK) type = frameNs = 0;
                super.startMasterElement(id, at, size);
            }
            @Override protected void integerElement(int id, long v) throws ParserException {
                if (id == TYPE) type = v; else if (id == DURATION) frameNs = v;
                super.integerElement(id, v);
            }
            @Override protected void endMasterElement(int id) throws ParserException {
                if (id == TRACK && type == VIDEO && fps == 0) fps = FilmRate.known(frameNs);
                super.endMasterElement(id);
            }
        }
    }
    // the surface the picture goes to: made, resized, gone (a picture with no surface shows nothing)
    static void watch(SurfaceView v) {
        v.getHolder().addCallback(new SurfaceHolder.Callback() {
            @Override public void surfaceCreated(@NonNull SurfaceHolder h) { SbPlayer.xlog("video surface created"); }
            @Override public void surfaceChanged(@NonNull SurfaceHolder h, int fmt, int w, int ht) { SbPlayer.xlog("video surface " + w + "x" + ht); }
            @Override public void surfaceDestroyed(@NonNull SurfaceHolder h) { SbPlayer.xlog("video surface destroyed"); }
        });
    }

    // "dvhe.07.06" (Media3 names profiles 4, 5 and 7 "dvhe", 8 "hev1" and 9 "avc3"; an MP4's sample entry can say "dvh1")
    static boolean profile7(Format f) {
        if (!MimeTypes.VIDEO_DOLBY_VISION.equals(f.sampleMimeType) || f.codecs == null) return false;
        String c = f.codecs.toLowerCase(Locale.US);
        return c.startsWith("dvhe.07") || c.startsWith("dvh1.07");
    }
    /* a rooted Amlogic box with a driver that puts profile 7's two layers together (dvfel, a module of its own). It gives
       HDR10 to a screen without Dolby Vision, so the screen is not asked. Readable by apps only once its module is in use */
    static boolean felDriver() { return new java.io.File("/dev/dvfel").canRead(); }
    // asked each time: a box can be plugged into another TV
    static boolean displayDv(Context c) {
        try {
            DisplayManager dm = (DisplayManager) c.getSystemService(Context.DISPLAY_SERVICE);
            Display d = dm != null ? dm.getDisplay(Display.DEFAULT_DISPLAY) : null;
            Display.HdrCapabilities hc = d != null ? d.getHdrCapabilities() : null;
            if (hc != null) for (int t : hc.getSupportedHdrTypes()) if (t == Display.HdrCapabilities.HDR_TYPE_DOLBY_VISION) return true;
        } catch (Exception e) { /* unknown: no Dolby Vision */ }
        return false;
    }
}

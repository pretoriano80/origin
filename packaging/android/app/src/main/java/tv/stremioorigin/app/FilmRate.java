package tv.stremioorigin.app;

/* The film's frame rate for "Match the film's frame rate", where Media3 gives none: a Matroska file (most films from addons)
   and a transport stream. Matroska says how long a frame lasts (known()); otherwise the rate is worked out from the times of
   the first pictures shown (add()). Only one of the rates films are made in counts, and only when the times fit it alone: the
   TV goes black for a moment when it switches, so a doubtful rate switches nothing. Nothing of Android's here: tests/filmrate */
final class FilmRate {
    private static final double[] RATES = {
        24000 / 1001.0, 24, 25, 30000 / 1001.0, 30, 48, 50, 60000 / 1001.0, 60, 100, 120000 / 1001.0, 120
    };
    // the film rate a frame's length says; 0 when it is none of them (24 and 23.976 are 0.1 % apart)
    static float known(long frameNs) {
        if (frameNs > 0) for (double r : RATES) if (Math.abs(1e9 / frameNs / r - 1) < 0.0004) return (float) r;
        return 0;
    }

    static final long WINDOW_US = 2_500_000;   // in it 23.976 and 24 move 2.5 ms apart, more than rounded times can hide
    static final long LIMIT_US = 10_000_000;   // no rate in the first pictures: none is looked for later, in the middle of the film
    static final long SLACK_US = 1100;         // Matroska's times are whole milliseconds
    private final long[] at = new long[400];
    private int n;
    private long seen;
    private boolean done;

    // a picture's time as it goes to the screen (one thread): the rate, once, when it is known; else 0
    float add(long us) {
        if (done) return 0;
        if (n > 0) {
            long d = us - at[n - 1];
            if (d <= 0 || d > 300_000) n = 0;   // a seek, a gap: from here again
            else seen += d;
        }
        if (n == at.length) n = 0;
        at[n++] = us;
        float r = 0;
        if (us - at[0] >= WINDOW_US) {
            r = fit();
            n = 0;
        }
        done = r > 0 || seen > LIMIT_US;
        return r;
    }
    // the one rate whose frames all these times lie on (a dropped picture leaves a hole, few may)
    private float fit() {
        double found = 0;
        for (double r : RATES) {
            double frame = 1e6 / r, lo = 0, hi = 0;
            long k = 0;
            int next = 0;
            for (int i = 1; i < n; i++) {
                long step = Math.round((at[i] - at[i - 1]) / frame);
                if (step == 1) next++;
                k += step;
                double off = at[i] - at[0] - k * frame;
                lo = Math.min(lo, off);
                hi = Math.max(hi, off);
            }
            if (hi - lo > SLACK_US || next < (n - 1) * 0.9) continue;
            if (found > 0) return 0;
            found = r;
        }
        return (float) found;
    }
}

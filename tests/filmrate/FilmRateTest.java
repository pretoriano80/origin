package tv.stremioorigin.app;

import java.util.Random;
import java.util.function.IntToDoubleFunction;

/* FilmRate: the rate of a film from its frames' length or from the times of its first pictures, and no rate at all when the
   times do not fit one (the TV goes black for a moment when it switches). */
public final class FilmRateTest {
    static int fails;
    static void ok(boolean c, String what) {
        System.out.println((c ? "  ok    " : "  FAIL  ") + what);
        if (!c) fails++;
    }
    static double endedAt;
    // the answer for pictures at us(i), as the player hands them over; keep(i) false: a dropped one
    static float run(int pictures, IntToDoubleFunction us, java.util.function.IntPredicate keep) {
        FilmRate m = new FilmRate();
        float r = 0;
        endedAt = -1;
        for (int i = 0; i < pictures; i++) {
            if (!keep.test(i)) continue;
            float g = m.add((long) us.applyAsDouble(i));
            if (g > 0) {
                if (r > 0) return -1;   // (told once)
                r = g;
                endedAt = (us.applyAsDouble(i) - us.applyAsDouble(0)) / 1e6;
            }
        }
        return r;
    }
    static double ms(double us) { return Math.round(us / 1000) * 1000.0; }

    public static void main(String[] a) {
        double[] rates = { 24000 / 1001.0, 24, 25, 30000 / 1001.0, 30, 48, 50, 60000 / 1001.0, 60, 100, 120000 / 1001.0, 120 };
        ok(FilmRate.known(41708333) == (float) (24000 / 1001.0) && FilmRate.known(41666666) == 24 && FilmRate.known(40000000) == 25
            && FilmRate.known(33366667) == (float) (30000 / 1001.0) && FilmRate.known(20000000) == 50, "a frame's length");
        ok(FilmRate.known(0) == 0 && FilmRate.known(42000000) == 0 && FilmRate.known(41000000) == 0 && FilmRate.known(33000000) == 0
            && FilmRate.known(41687500) == 0, "a length of no film rate (rounded to a millisecond, between two rates)");
        for (double r : rates) {
            double f = 1e6 / r;
            boolean good = true;
            for (int start = 0; start < 40; start++) {   // (where rounding falls)
                final double o = start * 137_731.0 + 90_000_000_000.0 * (start % 2);
                good &= run(2000, i -> ms(o + i * f), i -> true) == (float) r && endedAt < 2.7;
                good &= run(2000, i -> Math.floor((o + i * f) / 1000) * 1000, i -> true) == (float) r;
                good &= run(2000, i -> o + i * f, i -> true) == (float) r;
                Random d = new Random(start);
                boolean[] gone = new boolean[2000];
                for (int i = 0; i < gone.length; i++) gone[i] = d.nextInt(100) < 3;
                good &= run(2000, i -> ms(o + i * f), i -> !gone[i]) == (float) r;
            }
            ok(good, String.format("%.3f pictures a second, whole milliseconds, some dropped", r));
        }
        double f = 1001e6 / 24000;
        ok(run(2000, i -> ms(i * f + (i > 30 ? 600e6 : 0)), i -> true) == (float) (24000 / 1001.0), "a seek in the first pictures");
        ok(run(4000, i -> ms((i / 2 * 5 + i % 2 * 2) * 1001e6 / 60000), i -> true) == 0, "24 in 60 (3:2): no rate");
        Random j = new Random(7);
        double[] off = new double[4000];
        for (int i = 0; i < off.length; i++) off[i] = j.nextInt(12000);
        ok(run(4000, i -> i * f + off[i], i -> true) == 0, "uneven times: no rate");
        ok(run(4000, i -> i * 1e6 / 27, i -> true) == 0 && run(4000, i -> i * 1e6 / 23.988, i -> true) == 0, "27, and a rate between two: none");
        ok(run(4000, i -> i * f, i -> i % 2 == 0) == 0, "every other picture dropped: no rate");
        ok(run(9000, i -> i < 280 ? i * f + off[i] : i * f, i -> true) == 0, "even times only after 11 s: too late to switch");
        System.out.println(fails == 0 ? "film rate passed" : fails + " FAILED");
        System.exit(fails == 0 ? 0 : 1);
    }
}

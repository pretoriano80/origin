/* Which rate the screen takes frames at, and when to find out again. A TV runs its panel for what it shows (50 for
   Live TV, 48 after a film, 60 for most else) and stays so for a while in the app opened next: a rate read once was
   kept until the app closed. Time and the screen are handed in, so it is tested without a TV (tests/hzwatch). Main
   thread. */
#ifndef SB_HZWATCH_H
#define SB_HZWATCH_H
#define HZW_N 60 /* frames timed for one reading, about a second */
#define HZW_SURE 12 /* as many even ones in a row are enough for a screen slower than the app */
#define HZW_CALM_S 1 /* nothing pressed for this long first */
typedef struct {
  int off; /* SB_HZ, SB_PACE or the driver's own wait: nothing is read */
  int again; /* read again later; 0: once, at the first quiet moment */
  int base, cur; /* the rate read last; the one in use (a 25 or 50 fps clip not read yet: 50) */
  int due; /* a reading is wanted at the next quiet moment */
  int reading, film; /* now; of a film's screen */
  int clip, clipDone; /* a video is loaded; its screen has been read, or cannot be */
  int tries, clipTries, n, same; /* same: readings in a row that changed nothing */
  double next, readAt, clipAt, last; /* ms */
  float iv[HZW_N], med;
} HzWatch;
typedef struct {
  double now; /* ms, right after the swap */
  float idle; /* seconds since a key */
  int quiet; /* no player, no video, no picture on its way */
  int film; /* a film plays in the player, steadily */
  int loaded; /* any video, a trailer behind Home too */
  float fps; /* of that video, 0 when not known */
} HzIn;
enum {
  HZW_START = 1, /* the driver waits for the screen from now on, and the app paces at 60 */
  HZW_STOP = 2, /* no longer */
  HZW_READ = 4, /* 60 frames timed: med, and base when a rate matched */
  HZW_RATE = 8 /* pace at cur */
};
void hzw_init(HzWatch *w, int off, int again);
void hzw_back(HzWatch *w); /* the app is in front again: another one may have changed the screen */
unsigned hzw_frame(HzWatch *w, const HzIn *in); /* each drawn frame; HZW_ bits */
int hzw_match(float *iv, int n, float *med); /* frame times (sorted here) -> 48, 50, 60, or 0 */
#endif

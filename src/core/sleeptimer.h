/* The player's sleep timer: its button steps through these. The clock runs on from one episode to the next, and while
   the film is paused. No state of its own beyond this struct, so it can be tested alone (tests/sleeptimer) */
#ifndef SB_SLEEPTIMER_H
#define SB_SLEEPTIMER_H
enum { SLEEP_OFF = 0, SLEEP_EPISODE = -1 }; /* else minutes */
typedef struct {
  int mode; /* SLEEP_OFF, the minutes chosen, or SLEEP_EPISODE: no next episode by itself */
  double at; /* when it goes off (seconds, app_now) */
  int warned;
} SleepTimer;
enum { SLEEP_NOTHING, SLEEP_WARN, SLEEP_NOW };
static inline void sleep_step(SleepTimer *s, double now, int episodes) {
  static const int M[] = { SLEEP_OFF, 15, 30, 45, 60, 90, SLEEP_EPISODE };
  int n = (int)(sizeof M / sizeof M[0]) - !episodes, i = 0;
  while (i < n && M[i] != s->mode)
    i++;
  s->mode = M[i + 1 < n ? i + 1 : 0];
  s->at = now + s->mode * 60.0;
  s->warned = 0;
}
/* the minutes left, rounded up; 0 when no clock runs */
static inline int sleep_left(const SleepTimer *s, double now) {
  double d = s->mode > 0 ? s->at - now : 0;
  return d > 0 ? (int)((d + 59.999) / 60) : 0;
}
/* the last seconds, when the sound goes down slowly: how many are left, 0 before them and when no clock runs */
#define SLEEP_FADE_S 20
static inline double sleep_fading(const SleepTimer *s, double now) {
  double d = s->mode > 0 ? s->at - now : 0;
  return d > 0 && d <= SLEEP_FADE_S ? d : 0;
}
static inline int sleep_tick(SleepTimer *s, double now) {
  if (s->mode <= 0)
    return SLEEP_NOTHING;
  if (now >= s->at) {
    s->mode = SLEEP_OFF;
    return SLEEP_NOW;
  }
  if (!s->warned && now >= s->at - 60) {
    s->warned = 1;
    return SLEEP_WARN;
  }
  return SLEEP_NOTHING;
}
#endif

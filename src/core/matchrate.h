#pragma once
/* The refresh rate the TV is asked for while a film is open (tvOS: platform/tvos/displayrate.m). Each change is a
   moment of black screen, so there are as few as can be: one when the film's own rate is known, none for a next episode
   of the same rate (the player stays open, or is open again within 3 s), one back to the system's own rate after the
   film. Pure logic, times in ms. */
typedef struct {
  float asked; /* 0: the system's own rate */
  unsigned leftAt; /* the player was last open */
} MatchRate;

/* once a frame; on: the setting; open: the player is; fps: the film's, 0 while it is not known. The rate to have now */
static inline float match_rate(MatchRate *m, int on, int open, float fps, unsigned now) {
  if (open)
    m->leftAt = now;
  if (!on || (!open && now - m->leftAt >= 3000))
    m->asked = 0;
  else if (open && fps > 0) {
    float want = fps > 23 && fps < 61 ? fps : 0; /* (a file's odd or variable rate is no rate a TV has) */
    if (want - m->asked > 0.01f || m->asked - want > 0.01f)
      m->asked = want;
  }
  return m->asked;
}

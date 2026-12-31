/* Keeping this TV in step with the account: the library and the addon list a moment after start, the
   library again when the app comes back to the front and every few minutes while the remote rests, and the
   board on screen rebuilt in place whenever something changed. */
#ifndef SB_SYNC_H
#define SB_SYNC_H
void sync_init(void); /* at start, before the first screen */
void sync_tick(void);
/* The library is asked for again every four minutes while the remote rests, not in the middle of a move. With nobody at
   it for a quarter of an hour (a TV left on Home all night) every half hour will do, and at once when somebody is back.
   Not while a film plays, or with the app away: once that is over. idleLong: kept by the caller, 0 at first */
static inline int sync_idle_due(int *idleLong, double since, double idle, int busy) {
  int back = *idleLong && idle < 20;
  *idleLong = idle > 900;
  if (busy)
    return 0;
  return since >= 240 && (back || (idle > 20 && (!*idleLong || since >= 1800)));
}
void sync_away_tick(void); /* webOS-only delayed artwork purge while the main loop is idle */
void sync_after_switch(void);
void sync_addons_again(void); /* the addons asked for again, the boards made again when they changed */
void sync_addons_came(void); /* the account's addons changed: said, and the boards made again */
void sync_home_changed(void); /* Nuvio's Home settings changed: Home rebuilds in a pause of the remote */
/* another profile is in use: its addons and library brought up to date, boards rebuilt if they changed */ /* once a
                                                                                                              frame
                                                                                                            */
#endif

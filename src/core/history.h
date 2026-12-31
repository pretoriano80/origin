#ifndef SB_HISTORY_H
#define SB_HISTORY_H
enum { HISTORY_OFF, HISTORY_TRAKT, HISTORY_SIMKL };
int history_service(void);
int history_registered(int service); /* this build, or this device's history-apps.json, has an app for it */
void history_connect(int service, void (*changed)(void));
void history_cancel(void);
void history_disconnect(void);
void history_tick(void); /* once a frame: asks again for a token that could not be renewed */
void history_completed(const char *imdb, int series, int season, int episode);
#endif

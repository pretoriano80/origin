/* "Who's watching?": an account's profiles (Nuvio's, or a Stremio account's kept on this device) and a locked profile's
   PIN, over whatever is on screen. */
#ifndef SB_PROFILES_H
#define SB_PROFILES_H
enum {
  PF_START,
  PF_SIGNIN,
  PF_SWITCH
}; /* at launch (Home ready behind it), right after signing in, from the top bar or Settings */
void profiles_open(int mode);
int profiles_back_leaves(void); /* 1 when Back now would close the app (a locked profile asked for at the start) */
int profiles_is_open(void);
int profiles_pin_up(void); /* the PIN pad is up: a remote's number keys are for it (app_text) */
void profiles_at_start(void); /* at launch: asks if the setting says so; a locked last profile always asks */
int profile_avatar_draw(const char *av, float x, float y,
                        float D); /* a profile's picture in a circle of D; 0 when not (yet) there */
int profile_avatar_draw_r(const char *av, float x, float y, float D, float r); /* the same, corners of radius r */
/* the profile menu's way in: switch to the profile at list position i (no PIN), or its PIN pad; back() runs when Back
   leaves the pad (the menu takes the keys again) */
void profiles_switch(int i);
void profiles_open_pin(int i, void (*back)(void));
/* Settings, a Stremio account's profiles (kept on this device): the add form at once; the pad that chooses a PIN for
   the profile in use */
void profiles_open_add(void);
void profiles_open_set_pin(void);
void profiles_ask_pin(int i, void (*done)(int index)); /* a locked profile's pad, to prove the PIN: done(index) when right */
void profiles_open_rename(void); /* the form with the profile in use's name, to change it */
void kids_request(void);
int kids_active(void);
void kids_key(int k);
void kids_tick(float dt);
void kids_draw(void);
int kids_playable(const char *type, const char *id, const char *vid);
#endif

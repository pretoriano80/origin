/* The choices made in Settings, kept in one file on a USB drive and put back from it: after the app was installed
   again, or on another TV. Only the settings named in setbackup.c are written, never a sign-in, a key, an address, the
   library or a list (the drive may be read by anyone). pick and apply work on the tree they are given (tests/setbackup)
 */
#ifndef SB_SETBACKUP_H
#define SB_SETBACKUP_H
#include "cJSON.h"
#define SETBACKUP_FILE "origin-settings.json"
int setbackup_key(const char *key); /* 1: this one is kept */
cJSON *setbackup_pick(const cJSON *state); /* the file's "settings"; NULL: no memory */
int setbackup_apply(cJSON *state, const cJSON *settings); /* how many settings changed */

/* the drive is written and read by a thread, one at a time. 0: no drive, or one is at work */
int setbackup_save(void);
int setbackup_load(void);
typedef enum {
  SETBACKUP_NONE,
  SETBACKUP_BUSY,
  SETBACKUP_SAVED,
  SETBACKUP_SAVE_FAILED,
  SETBACKUP_LOADED, /* there is one to restore: ask, then setbackup_restore or setbackup_drop */
  SETBACKUP_NO_FILE,
  SETBACKUP_BAD_FILE
} SetBackupState;
SetBackupState setbackup_poll(double *at); /* main thread: how it ended, once; at: when the one found was made */
int setbackup_restore(void); /* 1: put back and saved. Most settings are read as the app starts: close it after */
void setbackup_drop(void);
#endif

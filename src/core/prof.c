/* The profiles of the account in use: Nuvio's, or a Stremio account's own on this device (see prof.h). */
#include "core/prof.h"
#include "core/stprof.h"
#include "core/stremio.h"
#include "core/recs.h"
#include <stdio.h>
#include <string.h>

int prof_local(void) {
  return !acct_is_nuvio();
}
int prof_count(void) {
  return prof_local() ? sp_count() : nv_profile_count();
}
int prof_get(int i, NvProfile *out) {
  return prof_local() ? sp_get(i, out) : nv_profile_get(i, out);
}
int prof_current(void) {
  return prof_local() ? sp_current() : nv_profile_current();
}
const char *prof_name(void) {
  return prof_local() ? sp_name() : nv_profile_name();
}
int prof_kept(int index) {
  return prof_local() ? 1 : nv_profile_kept(index);
}
void prof_select(int index) {
  if (!prof_local()) {
    nv_profile_select(index);
    acct_log("profile chosen");
    return;
  }
  if (index == sp_current())
    return;
  sp_select(index);
  sb_account_moved(); /* (anything still out for the old profile is dropped) */
  lib_invalidate();
  recs_account_changed();
  acct_log("profile chosen");
}
int prof_can_add(void) {
  return prof_local() ? sp_count() < SP_MAX : nv_profile_count() < 6; /* (Nuvio's limit) */
}
void prof_add(const char *name, NvDoneCb cb, void *ud) {
  if (!prof_local()) {
    nv_profile_add(name, cb, ud);
    return;
  }
  char main[64];
  const char *e = sb_user_email(), *at = strchr(e, '@');
  size_t n = at ? (size_t)(at - e) : strlen(e);
  snprintf(main, sizeof main, "%.*s", (int)(n < 20 ? n : 20), e);
  if (sp_add(name, main))
    cb(1, NULL, ud);
  else
    cb(0, "Couldn\xe2\x80\x99t add the profile", ud);
}
void prof_verify_pin(int index, const char *pin, NvDoneCb cb, void *ud) {
  if (!prof_local()) {
    nv_profile_verify_pin(index, pin, cb, ud);
    return;
  }
  int ok = sp_pin_check(index, pin);
  cb(ok, ok ? NULL : "Wrong PIN", ud);
}
int prof_scope(char *out, size_t cap) {
  int cur = prof_current();
  out[0] = 0;
  if (!cur)
    return 0;
  if (prof_local())
    sp_scope(cur, out, cap);
  else
    nv_scope(cur, out, cap);
  return 1;
}
int prof_remove(int index) {
  return prof_local() && sp_remove(index);
}
int prof_pin_set(int index, const char *pin) {
  if (!prof_local() || index < 1 || index > SP_MAX)
    return 0;
  sp_pin_set(index, pin);
  return 1;
}
int prof_rename(int index, const char *name) {
  return prof_local() && sp_rename(index, name);
}
int prof_color_set(int index, unsigned rgb) {
  if (!prof_local())
    return 0;
  sp_set_color(index, rgb);
  return 1;
}

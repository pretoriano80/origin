/* A stream remembered while its debrid file was still downloading is the same stream when the addon lists it again as
   cached: it is found by info hash / file name / link path, and takes the fresh state. */
#include "core/streamid.h"
#include <stdio.h>
#include <string.h>

static int fails;
#define CHECK(c)                                                    \
  do {                                                              \
    if (!(c)) {                                                     \
      fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #c);          \
      fails++;                                                      \
    }                                                               \
  } while (0)

static Stream mk(const char *addon, const char *url, const char *file, StreamCache c, const char *title) {
  Stream s;
  memset(&s, 0, sizeof s);
  snprintf(s.addon, sizeof s.addon, "%s", addon);
  snprintf(s.url, sizeof s.url, "%s", url);
  snprintf(s.filename, sizeof s.filename, "%s", file);
  snprintf(s.title, sizeof s.title, "%s", title);
  s.cache = c;
  return s;
}
#define H1 "0123456789abcdef0123456789ABCDEF01234567"
#define H2 "ffffffffffffffffffffffffffffffffffffffff"

int main(void) {
  Stream old = mk("Torrentio", "https://t.example/resolve/alldebrid/KEY/" H1 "/null/0/film.mkv", "film.mkv",
                  STREAM_CACHE_PENDING, "[AD download]");
  Stream now = mk("Torrentio", "https://t.example/resolve/alldebrid/KEY/" H1 "/null/0/film.mkv?x=1", "film.mkv",
                  STREAM_CACHE_READY, "[AD+]");
  CHECK(sb_stream_same(&old, &now));
  CHECK(sb_stream_refresh(&old, &now) == 1);
  CHECK(old.cache == STREAM_CACHE_READY && !strcmp(old.title, "[AD+]"));
  CHECK(sb_stream_refresh(&old, &now) == 0); /* nothing left to change */

  Stream other = mk("Torrentio", "https://t.example/resolve/alldebrid/KEY/" H2 "/null/0/film.mkv", "film.mkv",
                    STREAM_CACHE_READY, "");
  CHECK(!sb_stream_same(&old, &other)); /* another torrent, same file name */
  Stream addon2 = now;
  snprintf(addon2.addon, sizeof addon2.addon, "Comet");
  CHECK(!sb_stream_same(&old, &addon2)); /* another addon */
  addon2 = now;
  addon2.addonKey = 7;
  old.addonKey = 7;
  CHECK(sb_stream_same(&old, &addon2)); /* the key decides when both have one */

  Stream a = mk("X", "https://x.example/dl/abc/file.mkv?t=1", "", STREAM_CACHE_PENDING, "");
  Stream b = mk("X", "https://x.example/dl/abc/file.mkv?t=2", "", STREAM_CACHE_UNKNOWN, "");
  CHECK(sb_stream_same(&a, &b)); /* no hash, no file name: the path */
  CHECK(sb_stream_refresh(&a, &b) && a.cache == STREAM_CACHE_UNKNOWN); /* the "download" mark is gone */
  Stream c = mk("X", "https://x.example/dl/zzz/file.mkv", "", STREAM_CACHE_READY, "");
  CHECK(!sb_stream_same(&a, &c));
  Stream p = mk("X", "p2p://" H1 "/0?", "", STREAM_CACHE_UNKNOWN, "");
  p.p2p = 1;
  CHECK(!sb_stream_same(&p, &p));
  Stream e;
  memset(&e, 0, sizeof e);
  CHECK(!sb_stream_same(&e, &e));
  /* a pack: one hash, two files; and the first same item decides */
  Stream pk1 = mk("T", "https://t.example/r/K/" H1 "/null/0/ep1.mkv", "ep1.mkv", STREAM_CACHE_PENDING, "x");
  Stream pk2[2] = {mk("T", "https://t.example/r/K/" H1 "/null/1/ep2.mkv", "ep2.mkv", STREAM_CACHE_READY, "y"),
                   mk("T", "https://t.example/r/K/" H1 "/null/0/ep1.mkv", "ep1.mkv", STREAM_CACHE_READY, "z")};
  CHECK(!sb_stream_same(&pk1, &pk2[0]));
  CHECK(sb_stream_refresh_first(&pk1, pk2, 2) && !strcmp(pk1.title, "z"));
  Stream dup[2] = {pk2[1], pk2[1]};
  snprintf(dup[1].title, sizeof dup[1].title, "later");
  Stream pk3 = pk1;
  pk3.cache = STREAM_CACHE_PENDING;
  CHECK(sb_stream_refresh_first(&pk3, dup, 2) && !strcmp(pk3.title, "z")); /* first listing wins */
  /* the name a file is kept under: the same for a refreshed link, another for another file */
  char f1[360], f2[360];
  Stream k1 = mk("T", "https://cdn.example/a/1?token=x", "film.mkv", STREAM_CACHE_READY, "x"), k2 = k1;
  snprintf(k2.url, sizeof k2.url, "https://cdn.example/b/2?token=y");
  CHECK(sb_stream_file_id(&k1, f1, sizeof f1) && sb_stream_file_id(&k2, f2, sizeof f2) && !strcmp(f1, f2));
  k1.size = k2.size = 5e9;
  snprintf(k2.url, sizeof k2.url, "https://cdn.example/" H1); /* (forty digits that change with the link) */
  CHECK(sb_stream_file_id(&k1, f1, sizeof f1) && sb_stream_file_id(&k2, f2, sizeof f2) && !strcmp(f1, f2));
  k2.size = 6e9;
  CHECK(sb_stream_file_id(&k2, f2, sizeof f2) && strcmp(f1, f2));
  CHECK(sb_stream_file_id(&pk2[0], f1, sizeof f1) && sb_stream_file_id(&pk2[1], f2, sizeof f2) && strcmp(f1, f2));
  k1.filename[0] = 0;
  CHECK(!sb_stream_file_id(&k1, f1, sizeof f1) && !f1[0]); /* a link and a size alone: any encode could have them */
  snprintf(k1.hash, sizeof k1.hash, "8e245d9679d31e12");
  CHECK(sb_stream_file_id(&k1, f1, sizeof f1));
  /* a remembered link: how old it is decides, a P2P one never lapses */
  Stream o = a;
  double clock = 1800000000000.0;
  CHECK(!sb_stream_stale(&o, clock)); /* just picked, not a remembered one */
  o.savedAt = 1;
  CHECK(sb_stream_stale(&o, clock));
  o.savedAt = clock - 3600e3;
  CHECK(!sb_stream_stale(&o, clock));
  o.savedAt = clock - 3 * 86400e3;
  CHECK(sb_stream_stale(&o, clock));
  o.savedAt = clock + 86400e3;
  CHECK(sb_stream_stale(&o, clock));
  p.savedAt = 1;
  CHECK(!sb_stream_stale(&p, clock));
  char ih[41];
  CHECK(sb_magnet_hash("c12fe1c06bba254a9dc9f519b335aa7c1367a88a&dn=x", ih) &&
        !strcmp(ih, "c12fe1c06bba254a9dc9f519b335aa7c1367a88a"));
  CHECK(sb_magnet_hash("YEX6DQDLXISUVHOJ6UM3GNNKPQJWPKEK&dn=x", ih) &&
        !strcmp(ih, "c12fe1c06bba254a9dc9f519b335aa7c1367a88a"));
  CHECK(sb_magnet_hash("yex6dqdlxisuvhoj6um3gnnkpqjwpkek", ih) &&
        !strcmp(ih, "c12fe1c06bba254a9dc9f519b335aa7c1367a88a"));
  CHECK(!sb_magnet_hash("c12fe1c06bba254a9dc9f519b335aa7c1367a88&tr=", ih)); /* one digit short */
  CHECK(!sb_magnet_hash("c12fe1c06bba254a9dc9f519b335aa7c1367a88a0", ih)); /* one too many */
  CHECK(!sb_magnet_hash("c12fe1c06bba254a9dc9f519b335aa7c1367a88g", ih));
  CHECK(!sb_magnet_hash("YEX6DQDLXISUVHOJ6UM3GNNKPQJWPKE1", ih)); /* 0, 1, 8 and 9 are not in base32 */
  CHECK(!sb_magnet_hash("", ih));
  StreamAddon ad[3] = { { "Other", 1 }, { "Torbox", 2 }, { "Torbox", 3 } };
  Stream from = { 0 };
  snprintf(from.addon, sizeof from.addon, "Torbox");
  from.addonKey = 3;
  CHECK(sb_stream_addon_at(&from, ad, 3) == 2);
  from.addonKey = 9; /* set up again: at another address */
  CHECK(sb_stream_addon_at(&from, ad, 2) == 1);
  CHECK(sb_stream_addon_at(&from, ad, 3) == -1);
  CHECK(sb_stream_addon_at(&from, ad, 1) == -1);
  from.addonKey = 0; /* saved by an old build */
  CHECK(sb_stream_addon_at(&from, ad, 3) == 1);
  if (fails)
    return 1;
  puts("streamid: ok");
  return 0;
}

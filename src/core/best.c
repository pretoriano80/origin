/* The best stream for this TV: Settings > Playback > "Play the best stream automatically". Play starts,
   without the list, the stream that suits this TV and this connection. What the TV can show and decode is
   asked once (its panel, HDR / Dolby Vision, the codecs its media engine takes), the connection is measured
   once when the setting is switched on. Each stream is read from its own text: resolution, HDR, audio,
   source, size (with the running time: its bitrate), seeds. Debrid files are taken at the best quality the
   TV and the line carry, P2P streams need live peers. The scoring is the web app's, number for number. */
#include "core/best.h"
#include "core/i18n.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <ctype.h>
#include <math.h>
#include <stdint.h>
#include <limits.h>
#ifndef SB_BEST_PURE
#include "core/addons.h"
#include "core/app.h"
#include "core/audiolang.h"
#include "core/json.h"
#include "core/net.h"
#include "core/p2p.h"
#include "core/store.h"
#include "core/subs.h"
#include "platform/plat.h"
#include <pthread.h>
#include <time.h>
#include <SDL2/SDL.h>
#endif

/* ---- reading the text ----------------------------------------------------------------------------- */
/* \b as the web reads it: letters, digits and _ are word characters, everything else (UTF-8 bytes included) is not */
static int wch(unsigned char c) {
  return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_';
}
static int is_dig(unsigned char c) {
  return c >= '0' && c <= '9';
}
static int word_at(const char *s, const char *p, size_t n, int before, int after) {
  return (!before || p == s || !wch((unsigned char)p[-1])) && (!after || !wch((unsigned char)p[n]));
}
static int find_w(const char *s, const char *w, int before, int after) {
  size_t n = strlen(w);
  for (const char *p = s; (p = strstr(p, w)); p++)
    if (word_at(s, p, n, before, after))
      return 1;
  return 0;
}
static int has_word(const char *s, const char *w) {
  return find_w(s, w, 1, 1);
}
static void lower(const char *s, char *out, size_t cap) {
  size_t i = 0;
  for (; s[i] && i + 1 < cap; i++) {
    unsigned char c = (unsigned char)s[i];
    out[i] = (char)(c >= 'A' && c <= 'Z' ? c + 32 : c);
  }
  out[i] = 0;
}
StreamCache best_stream_cache_label(const char *name, const char *description) {
  char raw[sizeof((Stream *)0)->name + sizeof((Stream *)0)->title], label[sizeof raw];
  snprintf(raw, sizeof raw, "%s %s", name, description);
  lower(raw, label, sizeof label);
  if (has_word(label, "uncached") || strstr(label, "not cached") || strstr(label, "needs to download") ||
      strstr(label, "download]") || strstr(label, "\xe2\x8f\xb3") || strstr(label, "\xe2\x8c\x9b"))
    return STREAM_CACHE_PENDING;
  int ready = has_word(label, "cached") || strstr(label, "\xe2\x9a\xa1");
  for (const char *p = label; (p = strchr(p, '[')); p++) {
    int n = 0;
    while (p[1 + n] >= 'a' && p[1 + n] <= 'z')
      n++;
    if (n < 2 || n > 3)
      continue;
    const char *tag = p + 1 + n;
    if (!strncmp(tag, "\xe2\xac\x87]", 4) || !strncmp(tag, "\xe2\xac\x87\xef\xb8\x8f]", 7))
      return STREAM_CACHE_PENDING;
    if (tag[0] == '+' && tag[1] == ']')
      ready = 1;
  }
  return ready ? STREAM_CACHE_READY : STREAM_CACHE_UNKNOWN;
}
static void blank(char *s, const char *set) {
  for (; *s; s++)
    if (strchr(set, *s))
      *s = ' ';
}
/* after p: an optional space, then an optional dash (the web's " ?-?") */
static const char *opt_sp_dash(const char *p) {
  if (*p == ' ')
    p++;
  if (*p == '-')
    p++;
  return p;
}

/* JavaScript's \s, in UTF-8: the length of the space at p, 0 when none */
static int js_space(const unsigned char *p) {
  if (*p == ' ' || (*p >= 9 && *p <= 13))
    return 1;
  if (p[0] == 0xc2 && p[1] == 0xa0)
    return 2;
  if (p[0] == 0xe1 && p[1] == 0x9a && p[2] == 0x80)
    return 3;
  if (p[0] == 0xe2 && p[1] == 0x80 && ((p[2] >= 0x80 && p[2] <= 0x8a) || p[2] == 0xa8 || p[2] == 0xa9 || p[2] == 0xaf))
    return 3;
  if (p[0] == 0xe2 && p[1] == 0x81 && p[2] == 0x9f)
    return 3;
  if (p[0] == 0xe3 && p[1] == 0x80 && p[2] == 0x80)
    return 3;
  if (p[0] == 0xef && p[1] == 0xbb && p[2] == 0xbf)
    return 3;
  return 0;
}
/* everything the addon says about a stream, as the web joins it: spaces folded, at most 600 UTF-16 units */
void best_stream_info(const Stream *s, char *out, size_t cap) {
  char raw[1200];
  snprintf(raw, sizeof raw, "%s %s %s", s->name[0] ? s->name : s->addon, s->title, s->filename);
  size_t o = 0;
  int units = 0, sp = 0;
  const unsigned char *p = (const unsigned char *)raw;
  while (*p == ' ' || js_space(p))
    p += js_space(p);
  while (*p && o + 5 < cap) {
    int k = js_space(p);
    if (k) {
      sp = 1;
      p += k;
      continue;
    }
    if (sp) {
      if (units >= 600)
        break;
      out[o++] = ' ';
      units++;
      sp = 0;
    }
    int len = *p < 0x80 ? 1 : *p >= 0xf0 ? 4 : *p >= 0xe0 ? 3 : *p >= 0xc0 ? 2 : 1, u = len == 4 ? 2 : 1;
    if (units + u > 600)
      break;
    for (int i = 0; i < len && p[i]; i++)
      out[o++] = (char)p[i];
    p += len;
    units += u;
  }
  out[o] = 0;
}

/* a picture's size written out ("1920x1080", as yt-dlp's addons name their sources): the class of its longer side */
static const char *size_named(const char *s) {
  for (const char *p = strchr(s, 'x'); p; p = strchr(p + 1, 'x')) {
    const char *b = p;
    while (b > s && isdigit((unsigned char)b[-1]))
      b--;
    size_t h = strspn(p + 1, "0123456789");
    if (p - b < 3 || p - b > 4 || h < 3 || h > 4 || (b > s && isalpha((unsigned char)b[-1])) ||
        isalpha((unsigned char)p[1 + h]))
      continue;
    int w = atoi(b), v = atoi(p + 1), n = w > v ? w : v;
    return n >= 3200 ? "4K" : n >= 2400 ? "1440p" : n >= 1700 ? "1080p" : n >= 1200 ? "720p" : "SD";
  }
  return "";
}
const char *best_res_of(const char *label) {
  char s[2048];
  lower(label, s, sizeof s);
  if (strstr(s, "2160p") || has_word(s, "4k") || has_word(s, "uhd"))
    return "4K";
  if (strstr(s, "1440p") || has_word(s, "2k"))
    return "1440p";
  if (strstr(s, "1080p") || has_word(s, "fhd"))
    return "1080p";
  if (strstr(s, "720p"))
    return "720p";
  if (strstr(s, "576p") || strstr(s, "480p") || has_word(s, "sd"))
    return "SD";
  return size_named(s);
}
/* Dolby Vision as best_hdr_of and the scoring both read it; s is lower case, "._" already blanked. dvp5, dvp7 and dvp8
   are the profile tags ("HDR.DVP8" is a hybrid), whole words as "dv" is: "dvp" inside another word never counts */
static int dv_named(const char *s) {
  return has_word(s, "dv") || has_word(s, "dovi") || has_word(s, "dolby vision") || has_word(s, "dolbyvision") ||
         has_word(s, "dvp5") || has_word(s, "dvp7") || has_word(s, "dvp8");
}
/* an HDR word, not the letters ("HDRip" is a source): the picture a TV without Dolby Vision falls back to */
static int hdr_base_named(const char *s) {
  return has_word(s, "hdr") || has_word(s, "hdr10") || has_word(s, "hdr10plus") || find_w(s, "hdr10p", 0, 1);
}
void best_hdr_of(const char *label, char *out, size_t cap) {
  char s[2048];
  lower(label, s, sizeof s);
  blank(s, "._");
  int dv = dv_named(s);
  const char *h = (strstr(s, "hdr10+") || strstr(s, "hdr10 +") || strstr(s, "hdr10plus") || strstr(s, "hdr10 plus") ||
                   find_w(s, "hdr10p", 0, 1))
                      ? "HDR10+"
                  : has_word(s, "hdr10")        ? "HDR10"
                  : (has_word(s, "hdr") && !dv) ? "HDR"
                  : has_word(s, "hlg")          ? "HLG"
                                                : "";
  snprintf(out, cap, "%s%s%s", dv ? "DV" : "", dv && *h ? " · " : "", h);
}
/* "dts", the web's " ?-?", then what must follow (and a word end after it when asked) */
static int dts_then(const char *s, const char *tail, int end) {
  size_t n = strlen(tail);
  for (const char *p = s; (p = strstr(p, "dts")); p++) {
    const char *q = opt_sp_dash(p + 3);
    if (!strncmp(q, tail, n) && (!end || !wch((unsigned char)q[n])))
      return 1;
  }
  return 0;
}
static int dts_hd_ma(const char *s) {
  for (const char *p = s; (p = strstr(p, "dts")); p++) {
    const char *q = opt_sp_dash(p + 3);
    if (!strncmp(q, "hd", 2) && !strncmp(opt_sp_dash(q + 2), "ma", 2))
      return 1;
  }
  return 0;
}
/* "dd" / "aac" then " ?[257] ?[01]" (5.1 written as 5 1, 51...), with the web's word ends when asked */
static int codec_ch(const char *s, const char *w, int bounds) {
  size_t n = strlen(w);
  for (const char *p = s; (p = strstr(p, w)); p++) {
    if (bounds && p > s && wch((unsigned char)p[-1]))
      continue;
    const char *q = p + n;
    if (*q == ' ')
      q++;
    if (*q != '2' && *q != '5' && *q != '7')
      continue;
    q++;
    if (*q == ' ')
      q++;
    if (*q != '0' && *q != '1')
      continue;
    q++;
    if (!bounds || !wch((unsigned char)*q))
      return 1;
  }
  return 0;
}
void best_audio_of(const char *label, char *out, size_t cap) {
  char s[2048];
  lower(label, s, sizeof s);
  blank(s, "._");
  const char *au = "";
  if (strstr(s, "truehd"))
    au = "TrueHD";
  else if (dts_then(s, "x", 1))
    au = "DTS:X";
  else if (dts_hd_ma(s) || dts_then(s, "ma", 1))
    au = "DTS-HD MA";
  else if (dts_then(s, "hd", 0))
    au = "DTS-HD";
  else if (has_word(s, "dts"))
    au = "DTS";
  else if (find_w(s, "ddp", 1, 0) || strstr(s, "dd+") || strstr(s, "eac3") || strstr(s, "e-ac3") ||
           strstr(s, "eac-3") || strstr(s, "e-ac-3") || strstr(s, "dolby digital plus"))
    au = "EAC3";
  else if (has_word(s, "dd") || codec_ch(s, "dd", 1) || has_word(s, "ac3") || has_word(s, "ac-3") ||
           strstr(s, "dolby digital"))
    au = "AC3";
  else if (has_word(s, "aac") || codec_ch(s, "aac", 0) || strstr(s, "aac2"))
    au = "AAC";
  else if (has_word(s, "opus"))
    au = "Opus";
  else if (has_word(s, "flac"))
    au = "FLAC";
  else if (has_word(s, "mp3"))
    au = "MP3";
  int atmos = strstr(s, "atmos") != NULL;
  char a[24];
  snprintf(a, sizeof a, "%s%s%s", au, *au && atmos ? " " : "", atmos ? "Atmos" : "");
  /* channels: the first "5 1" not glued to another number */
  char ch[8] = "";
  if (*a)
    for (const char *p = s; *p; p++)
      if (p[0] >= '1' && p[0] <= '9' && (p == s || (!is_dig((unsigned char)p[-1]) && p[-1] != '.')) &&
          (p[1] == ' ' || p[1] == '.') && (p[2] == '0' || p[2] == '1') && !is_dig((unsigned char)p[3])) {
        snprintf(ch, sizeof ch, "%c.%c", p[0], p[2]);
        break;
      }
  snprintf(out, cap, "%s%s%s", a, ch[0] ? " " : "", ch);
}
/* the file size in MB from "29.26 GB", "700 MB", "1,4 GiB" */
static double size_mb(const char *t) {
  for (const char *p = t; *p; p++) {
    if (!is_dig((unsigned char)*p))
      continue;
    const char *q = p;
    while (is_dig((unsigned char)*q))
      q++;
    if ((*q == '.' || *q == ',') && is_dig((unsigned char)q[1])) {
      q++;
      while (is_dig((unsigned char)*q))
        q++;
    }
    const char *e = q;
    while (*e == ' ')
      e++;
    char u[4] = { 0 };
    for (int i = 0; i < 3 && e[i]; i++)
      u[i] = (char)(e[i] >= 'A' && e[i] <= 'Z' ? e[i] + 32 : e[i]);
    int ul = !strncmp(u, "gb", 2)    ? 2
             : !strncmp(u, "gib", 3) ? 3
             : !strncmp(u, "mb", 2)  ? 2
             : !strncmp(u, "mib", 3) ? 3
                                     : 0;
    if (!ul || wch((unsigned char)e[ul]))
      continue;
    char num[48];
    size_t n = (size_t)(q - p) < sizeof num - 1 ? (size_t)(q - p) : sizeof num - 1;
    memcpy(num, p, n);
    num[n] = 0;
    char *c = strchr(num, ',');
    if (c)
      *c = '.';
    double v = atof(num);
    return u[0] == 'g' ? v * 1024 : v;
  }
  return 0;
}
/* a file's size in MB (1024 to the GB, as size_mb) from its bytes. Addons count a GB in thousands or in 1024s: when the
   text gives this same file's size either way, its number is the one, so every place says what the addon said. Else (a
   pack's size, or none) in thousands */
static double file_mb(double by, const char *t) {
  double said = size_mb(t);
  if (!isfinite(by) || by <= 0 || by >= 1e14)
    return said;
  double mb = by < 1e9 ? by / 1e6 : by / 1e9 * 1024, bin = by / 1048576;
  int same = said > 0 && ((mb > said * 0.95 && mb < said * 1.05) || (bin > said * 0.95 && bin < said * 1.05));
  return same ? said : mb;
}
double best_size_mb(const Stream *s, double bytes) {
  char t[2048];
  best_stream_info(s, t, sizeof t);
  return file_mb(bytes, t);
}
static int ci_eq(const char *p, const char *w) {
  for (; *w; p++, w++) {
    char c = *p >= 'A' && *p <= 'Z' ? *p + 32 : *p;
    if (c != *w)
      return 0;
  }
  return 1;
}
static int num_at(const char *p) {
  long v = 0;
  while (is_dig((unsigned char)*p) && v < 100000000)
    v = v * 10 + (*p++ - '0');
  return (int)v;
}
static int marked_num(const char *t, const char *mark) { /* the number right after the mark, or -1 */
  for (const char *p = t; (p = strstr(p, mark)); p++) {
    const char *q = p + strlen(mark);
    while (*q == ' ')
      q++;
    if (is_dig((unsigned char)*q))
      return num_at(q);
  }
  return -1;
}
/* the seeds a P2P stream announces ("👤 484", "👥 12", "🌱 45", "⇄ 45", "Seeders: 12", "12 seeds"), -1 when it does
   not say */
static int seeds_of(const char *t) {
  static const char *const MARK[] = { "\xf0\x9f\x91\xa4", "\xf0\x9f\x8c\xb1", "\xe2\x87\x84" };
  for (size_t i = 0; i < sizeof MARK / sizeof *MARK; i++) {
    int n = marked_num(t, MARK[i]);
    if (n >= 0)
      return n;
  }
  for (const char *p = t; *p; p++) {
    if (!ci_eq(p, "seed") || (p > t && wch((unsigned char)p[-1])))
      continue;
    const char *q = p + 4;
    if (ci_eq(q, "er"))
      q += 2;
    if (*q == 's' || *q == 'S')
      q++;
    while (*q == ' ')
      q++;
    if (*q == ':' || *q == '=')
      q++;
    while (*q == ' ')
      q++;
    if (is_dig((unsigned char)*q))
      return num_at(q);
  }
  for (const char *p = t; *p; p++) {
    if (!is_dig((unsigned char)*p))
      continue;
    const char *q = p;
    while (is_dig((unsigned char)*q))
      q++;
    while (*q == ' ')
      q++;
    if (ci_eq(q, "seed"))
      return num_at(p);
  }
  return marked_num(t, "\xf0\x9f\x91\xa5"); /* 👥 last: beside another mark it counts the peers */
}
static int res_n(const char *r) {
  return !strcmp(r, "4K")      ? 2160
         : !strcmp(r, "1440p") ? 1440
         : !strcmp(r, "1080p") ? 1080
         : !strcmp(r, "720p")  ? 720
         : !strcmp(r, "SD")    ? 480
                               : 0;
}
static double by_res(int r, double r2160, double r1440, double r1080, double r720, double r480) {
  return r == 2160 ? r2160 : r == 1440 ? r1440 : r == 1080 ? r1080 : r == 720 ? r720 : r480;
}
/* Number#toFixed(1): half-way cases round up on the exact decimal value, as the web shows sizes */
static void to_fixed1(double v, char *out, size_t cap) {
  if (!isfinite(v) || v < 0) {
    snprintf(out, cap, "0.0");
    return;
  }
  if (v >= 1e15) { /* "%.20f" below would not fit b */
    snprintf(out, cap, "%.1f", v);
    return;
  }
  char b[64];
  snprintf(b, sizeof b, "%.20f", v);
  char *d = strchr(b, '.');
  if (!d) {
    snprintf(out, cap, "%s.0", b);
    return;
  }
  int up = d[2] >= '5';
  d[2] = 0;
  if (up) {
    char *p = d + 1;
    for (;;) {
      if (p == d)
        p--;
      if (p < b) {
        memmove(b + 1, b, strlen(b) + 1);
        b[0] = '1';
        break;
      }
      if (*p == '9') {
        *p = '0';
        p--;
        continue;
      }
      (*p)++;
      break;
    }
  }
  snprintf(out, cap, "%s", b);
}

/* another track named beside a DTS / TrueHD one ("DTS-HD MA 5.1 + AC3", "TrueHD Atmos / DD 5.1"): the file has a
   sound this TV plays */
static int other_audio(const char *l) {
  return find_w(l, "ddp", 1, 0) || strstr(l, "dd+") || strstr(l, "eac3") || strstr(l, "e ac3") ||
         strstr(l, "dolby digital") || has_word(l, "dd") || codec_ch(l, "dd", 1) || has_word(l, "ac3") ||
         has_word(l, "aac") || codec_ch(l, "aac", 0) || has_word(l, "mp3") || has_word(l, "opus") ||
         has_word(l, "flac");
}

/* ---- the score ------------------------------------------------------------------------------------ */
/* One stream for this TV, as one sum: the picture it gives here (capped at the panel), its source, audio and
   bitrate, minus a little for whatever needs the TV's fallback (Dolby Vision on a panel without it plays its HDR
   / SDR base, HDR is tone-mapped, a DTS / TrueHD track leans on the file's other tracks), plus how surely it
   plays (a debrid file is there, a P2P stream has its seeds). Only what can't play at all is left out: cams, debrid
   files not cached yet, P2P streams without peers. */
/* the languages a stream's text names (its audio, as addons write it: words, short tags, flags), against the user's
   audio and subtitle languages: a stream in the first language first, then the second (Force original language: the
   title's own, then the default); one naming only others (a Russian dub for a French viewer) last, played only when
   nothing else can be; none named, the original: as it was */
static char prefAudio[8], prefSubs[8];
void best_set_langs(const char *audio, const char *subs) {
  snprintf(prefAudio, sizeof prefAudio, "%s", audio ? audio : "");
  snprintf(prefSubs, sizeof prefSubs, "%s", subs ? subs : "");
}
/* the languages of the choice being scored, while best_pick_l / best_lang_tier run; NULL: the old pair above, read
   as the web app reads it (its 18 languages, subtitle words not told apart) */
static const BestLangs *curLangs;
/* the preferences of the choice being scored (ceiling, source types, stream type); NULL: the defaults */
static const BestOrder *curOrd;
static const struct {
  const char *code, *w[9], *flag, *flag2;
  int indian; /* the India flag names Hindi only when no other Indian language is named */
} LANG[] = {
  { "eng", { "english", "eng", NULL }, "\xf0\x9f\x87\xac\xf0\x9f\x87\xa7", "\xf0\x9f\x87\xba\xf0\x9f\x87\xb8" },
  { "fre",
    { "french", "fre", "fra", "vf", "vff", "vfq", "vfi", "truefrench", "francais" },
    "\xf0\x9f\x87\xab\xf0\x9f\x87\xb7",
    NULL },
  { "spa",
    { "spanish", "spa", "esp", "castellano", "latino", "espanol", NULL },
    "\xf0\x9f\x87\xaa\xf0\x9f\x87\xb8",
    "\xf0\x9f\x87\xb2\xf0\x9f\x87\xbd" },
  { "ger", { "german", "ger", "deu", "deutsch", NULL }, "\xf0\x9f\x87\xa9\xf0\x9f\x87\xaa", NULL },
  { "ita", { "italian", "ita", "italiano", NULL }, "\xf0\x9f\x87\xae\xf0\x9f\x87\xb9", NULL },
  { "por",
    { "portuguese", "por", "dublado", "portugues", NULL },
    "\xf0\x9f\x87\xb5\xf0\x9f\x87\xb9",
    "\xf0\x9f\x87\xa7\xf0\x9f\x87\xb7" },
  { "rus", { "russian", "rus", NULL }, "\xf0\x9f\x87\xb7\xf0\x9f\x87\xba", NULL },
  { "ukr", { "ukrainian", "ukr", NULL }, "\xf0\x9f\x87\xba\xf0\x9f\x87\xa6", NULL },
  { "pol", { "polish", "pol", "lektor", NULL }, "\xf0\x9f\x87\xb5\xf0\x9f\x87\xb1", NULL },
  { "tur", { "turkish", "tur", NULL }, "\xf0\x9f\x87\xb9\xf0\x9f\x87\xb7", NULL },
  { "ara", { "arabic", "ara", NULL }, "\xf0\x9f\x87\xb8\xf0\x9f\x87\xa6", NULL },
  { "dut", { "dutch", "nld", NULL }, "\xf0\x9f\x87\xb3\xf0\x9f\x87\xb1", NULL },
  { "hin", { "hindi", "hin", NULL }, "\xf0\x9f\x87\xae\xf0\x9f\x87\xb3", NULL, 1 },
  { "jpn", { "japanese", "jpn", NULL }, "\xf0\x9f\x87\xaf\xf0\x9f\x87\xb5", NULL },
  { "kor", { "korean", "kor", NULL }, "\xf0\x9f\x87\xb0\xf0\x9f\x87\xb7", NULL },
  { "chi", { "chinese", "chi", "mandarin", NULL }, "\xf0\x9f\x87\xa8\xf0\x9f\x87\xb3", NULL },
  { "swe", { "swedish", "swe", NULL }, "\xf0\x9f\x87\xb8\xf0\x9f\x87\xaa", NULL },
  { "heb", { "hebrew", "heb", NULL }, "\xf0\x9f\x87\xae\xf0\x9f\x87\xb1", NULL },
  /* the rest by their full names only: their short tags (tam, tel, mal, kan...) are ordinary words and names */
  { "tam", { "tamil", NULL }, NULL, NULL, 1 },
  { "tel", { "telugu", NULL }, NULL, NULL, 1 },
  { "mal", { "malayalam", NULL }, NULL, NULL, 1 },
  { "kan", { "kannada", NULL }, NULL, NULL, 1 },
  { "ben", { "bengali", "bangla", NULL }, NULL, NULL, 1 },
  { "mar", { "marathi", NULL }, NULL, NULL, 1 },
  { "pan", { "punjabi", NULL }, NULL, NULL, 1 },
  { "tha", { "thai", NULL }, "\xf0\x9f\x87\xb9\xf0\x9f\x87\xad", NULL },
  { "ind", { "indonesian", NULL }, "\xf0\x9f\x87\xae\xf0\x9f\x87\xa9", NULL },
  { "vie", { "vietnamese", NULL }, "\xf0\x9f\x87\xbb\xf0\x9f\x87\xb3", NULL },
  { "dan", { "danish", NULL }, "\xf0\x9f\x87\xa9\xf0\x9f\x87\xb0", NULL },
  { "nor", { "norwegian", NULL }, "\xf0\x9f\x87\xb3\xf0\x9f\x87\xb4", NULL },
  { "fin", { "finnish", NULL }, "\xf0\x9f\x87\xab\xf0\x9f\x87\xae", NULL },
  { "gre", { "greek", NULL }, "\xf0\x9f\x87\xac\xf0\x9f\x87\xb7", NULL },
  { "cze", { "czech", NULL }, "\xf0\x9f\x87\xa8\xf0\x9f\x87\xbf", NULL },
  { "hun", { "hungarian", NULL }, "\xf0\x9f\x87\xad\xf0\x9f\x87\xba", NULL },
  { "rum", { "romanian", NULL }, "\xf0\x9f\x87\xb7\xf0\x9f\x87\xb4", NULL }
};
#define NLANG (int)(sizeof LANG / sizeof LANG[0])
#define NLANG_WEB 18 /* the web app's own languages: the old pair reads only these, as it does */
_Static_assert(sizeof LANG / sizeof LANG[0] <= 64, "the language mask is 64 bits");
typedef uint64_t LangMask;
#define LBIT(i) (UINT64_C(1) << (i))
/* "tamil subs", "subs tamil", "hindi esub": the word names the subtitles, not the sound */
static int subs_word(const char *p, size_t n) {
  static const char *const W[] = { "sub", "subs", "subbed", "subtitle", "subtitles", "esub", "esubs", "sdh", NULL };
  for (int k = 0; W[k]; k++)
    if (strlen(W[k]) == n && !strncmp(p, W[k], n))
      return 1;
  return 0;
}
static int audio_word(const char *l, const char *w) {
  size_t n = strlen(w);
  for (const char *p = l; (p = strstr(p, w)); p++) {
    if (!word_at(l, p, n, 1, 1))
      continue;
    const char *q = p + n;
    while (*q == ' ')
      q++;
    size_t m = 0;
    while (wch((unsigned char)q[m]))
      m++;
    if (m && subs_word(q, m))
      continue; /* the next word says subtitles */
    const char *e = p;
    while (e > l && e[-1] == ' ')
      e--;
    const char *b = e;
    while (b > l && wch((unsigned char)b[-1]))
      b--;
    if (e > b && subs_word(b, (size_t)(e - b)))
      continue; /* so does the one before */
    return 1;
  }
  return 0;
}
static int lang_index(const char *code);
/* two-letter codes as addons list a stream's languages ("✓ KO · SUB (EN)", "🗣 HI | TA | TE"): only in capitals, only
   inside such a list (after a ✓ / 🗣 / 🔊 mark, or beside another code), never after "SUB": "IT" or "HI" in a name is
   no language */
static const char *const ISO2[][2] = {
  { "eng", "EN" }, { "fre", "FR" }, { "spa", "ES" }, { "ger", "DE" }, { "ita", "IT" }, { "por", "PT" }, { "rus", "RU" },
  { "ukr", "UK" }, { "pol", "PL" }, { "tur", "TR" }, { "ara", "AR" }, { "dut", "NL" }, { "hin", "HI" }, { "jpn", "JA" },
  { "kor", "KO" }, { "chi", "ZH" }, { "swe", "SV" }, { "heb", "HE" }, { "tam", "TA" }, { "tel", "TE" }, { "mal", "ML" },
  { "kan", "KN" }, { "ben", "BN" }, { "mar", "MR" }, { "pan", "PA" }, { "tha", "TH" }, { "ind", "ID" }, { "vie", "VI" },
  { "dan", "DA" }, { "nor", "NO" }, { "fin", "FI" }, { "gre", "EL" }, { "cze", "CS" }, { "hun", "HU" }, { "rum", "RO" }
};
static int iso2_at(const char *s, const char *p) { /* index into ISO2 of a lone two-capital token at p, else -1 */
  if (!(p[0] >= 'A' && p[0] <= 'Z' && p[1] >= 'A' && p[1] <= 'Z') || (p > s && wch((unsigned char)p[-1])) ||
      wch((unsigned char)p[2]))
    return -1;
  for (int i = 0; i < (int)(sizeof ISO2 / sizeof ISO2[0]); i++)
    if (p[0] == ISO2[i][1][0] && p[1] == ISO2[i][1][1])
      return i;
  return -1;
}
/* the separator ending just before q (spaces skipped): its start, or NULL */
static const char *sep_before(const char *s, const char *q) {
  while (q > s && q[-1] == ' ')
    q--;
  if (q > s && strchr("|/+,", q[-1]))
    return q - 1;
  if (q - s >= 2 && (unsigned char)q[-2] == 0xc2 && (unsigned char)q[-1] == 0xb7)
    return q - 2; /* · */
  return NULL;
}
static int mark_before(const char *s, const char *q) {
  while (q > s && q[-1] == ' ')
    q--;
  static const char *const M[] = { "\xe2\x9c\x93", "\xe2\x9c\x94", "\xf0\x9f\x97\xa3", "\xf0\x9f\x94\x8a",
                                   "\xf0\x9f\x8e\xa7", "\xe2\x99\xaa", "\xe2\x99\xac", "\xf0\x9f\x8c\x90", NULL };
  for (int k = 0; M[k]; k++) {
    size_t n = strlen(M[k]);
    if ((size_t)(q - s) >= n && !memcmp(q - n, M[k], n))
      return 1;
  }
  return (size_t)(q - s) >= 6 && !strncasecmp(q - 6, "audio:", 6);
}
static LangMask codes_named(const char *raw) {
  LangMask m = 0;
  for (const char *p = raw; *p; p++) {
    int c = iso2_at(raw, p);
    if (c < 0)
      continue;
    /* back over the list it is in: other codes and separators, to what opens it */
    const char *q = p;
    int inList = 0, subs = 0;
    for (;;) {
      if (mark_before(raw, q)) {
        inList = 1;
        break;
      }
      const char *sp = sep_before(raw, q);
      const char *w = sp ? sp : q;
      while (w > raw && w[-1] == ' ')
        w--;
      const char *b = w;
      while (b > raw && wch((unsigned char)b[-1]))
        b--;
      if (w - b >= 3 && (!strncasecmp(b, "sub", 3)))
        subs = 1; /* "SUB EN · FR", "Subs: EN" */
      if (subs || !sp || w - b != 2 || iso2_at(raw, b) < 0)
        break;
      inList = 1; /* beside another code */
      q = b;
    }
    const char *a = p + 2;
    while (*a == ' ')
      a++;
    if (!inList && !subs && ((*a && strchr("|/+,", *a)) || ((unsigned char)a[0] == 0xc2 && (unsigned char)a[1] == 0xb7))) {
      const char *n = a + ((unsigned char)*a == 0xc2 ? 2 : 1);
      while (*n == ' ')
        n++;
      if (iso2_at(raw, n) >= 0)
        inList = 1; /* a code follows */
    }
    if (!strncasecmp(p + 2, " sub", 4))
      subs = 1; /* "EN SUB" */
    if (inList && !subs) {
      int i = lang_index(ISO2[c][0]);
      if (i >= 0)
        m |= LBIT(i);
    }
    p++;
  }
  return m;
}
/* the first two letters of every word of l, so that only the names that can be in it are searched for: there are over a
   hundred of them, for every stream of every answer */
static void word_starts(const char *l, uint32_t pair[26]) {
  memset(pair, 0, 26 * sizeof *pair);
  for (const char *p = l; *p; p++)
    if (p[0] >= 'a' && p[0] <= 'z' && p[1] >= 'a' && p[1] <= 'z' && (p == l || !wch((unsigned char)p[-1])))
      pair[p[0] - 'a'] |= UINT32_C(1) << (p[1] - 'a');
}
static LangMask langs_in(const char *raw, const char *l) {
  const char *flags = strstr(raw, "\xf0\x9f\x87"); /* how every flag begins */
  uint32_t starts[26];
  word_starts(l, starts);
  int strict = curLangs != NULL, nl = strict ? NLANG : NLANG_WEB, otherIndian = 0;
  LangMask m = strict ? codes_named(raw) : 0; /* (the web app reads no codes) */
  for (int i = 0; i < nl; i++) {
    int f = (m & LBIT(i)) != 0;
    for (int k = 0; k < 9 && LANG[i].w[k] && !f; k++) {
      const char *w = LANG[i].w[k];
      if ((starts[w[0] - 'a'] >> (w[1] - 'a') & 1) && (strict ? audio_word(l, w) : has_word(l, w)))
        f = 1;
    }
    if (f) {
      m |= LBIT(i);
      if (LANG[i].indian && strcmp(LANG[i].code, "hin"))
        otherIndian = 1;
    }
  }
  for (int i = 0; flags && i < nl; i++)
    if (!(m & LBIT(i)) &&
        ((LANG[i].flag && strstr(flags, LANG[i].flag)) || (LANG[i].flag2 && strstr(flags, LANG[i].flag2))) &&
        !(strict && LANG[i].indian && otherIndian))
      m |= LBIT(i); /* a flag (India's: Hindi, unless another Indian language is named) */
  return m;
}
/* a line an addon labels (AIOStreams and the like: "Áudio · 🇧🇷 🇬🇧", "Legendas · pt-BR · en"): 1 audio, 2 subtitles,
   0 none; *rest: what follows the label. A word label wants a separator or a mark after it ("Sub Zero" is a title) */
static int line_label(const char *p, const char **rest) {
  static const char *const A[] = { "audio",         "audios", "\xc3\x81udio", "\xc3\xa1udio", "\xc3\x81udios",
                                   "\xc3\xa1udios", NULL };
  static const char *const S[] = { "subtitles",
                                   "subtitle",
                                   "subs",
                                   "sub",
                                   "legendas",
                                   "legenda",
                                   "subt\xc3\xadtulos",
                                   "subtitulos",
                                   "sous-titres",
                                   "sous titres",
                                   "untertitel",
                                   "sottotitoli",
                                   "napisy",
                                   "altyaz\xc4\xb1",
                                   "altyazi",
                                   "\xd0\xa1\xd1\x83\xd0\xb1\xd1\x82\xd0\xb8\xd1\x82\xd1\x80\xd1\x8b",
                                   "\xd1\x81\xd1\x83\xd0\xb1\xd1\x82\xd0\xb8\xd1\x82\xd1\x80\xd1\x8b",
                                   "\xd8\xaa\xd8\xb1\xd8\xac\xd9\x85\xd8\xa9",
                                   NULL };
  while (*p == ' ' || *p == '\t')
    p++;
  if (!strncmp(p, "\xf0\x9f\x94\x8a", 4) || !strncmp(p, "\xf0\x9f\x97\xa3", 4)) { /* 🔊 🗣 */
    *rest = p + 4;
    return 1;
  }
  if (!strncmp(p, "\xf0\x9f\x92\xac", 4)) { /* 💬 */
    *rest = p + 4;
    return 2;
  }
  while ((unsigned char)*p >= 0xe2 || ((unsigned char)*p >= 0x80 && (unsigned char)*p < 0xc0) || *p == ' ')
    p++; /* another mark before the word ("📝 Legendas") */
  for (int k = 0; k < 2; k++)
    for (const char *const *w = k ? S : A; *w; w++) {
      size_t n = strlen(*w);
      if (strncasecmp(p, *w, n) || wch((unsigned char)p[n]))
        continue;
      const char *q = p + n;
      while (*q == ' ')
        q++;
      if (*q && !strchr(":|=", *q) && (unsigned char)*q < 0x80)
        continue;
      *rest = q;
      return k + 1;
    }
  return 0;
}
/* a lone two-letter code in a list: only separators, marks or the line's ends beside it ("pt-BR · en", "EN | FR",
   "(ES)"); a word of a sentence ("Português de Portugal", "no info"), "HE-AAC" or the region of "es-AR" is none */
static int listed_code(const char *s, const char *p) {
  if ((p > s && (wch((unsigned char)p[-1]) || p[-1] == '-')) || wch((unsigned char)p[2]))
    return 0;
  const char *b = p, *e = p + 2;
  if (*e == '-') { /* its region */
    if (!wch((unsigned char)e[1]) || !wch((unsigned char)e[2]) || wch((unsigned char)e[3]))
      return 0;
    e += 3;
  }
  while (b > s && b[-1] == ' ')
    b--;
  while (*e == ' ')
    e++;
  return (b == s || !wch((unsigned char)b[-1])) && !wch((unsigned char)*e);
}
/* where an audio line goes on with its subtitles ("EN · SUB (ES)", "EN | 💬 ES"): its length when it does not */
static size_t subs_from(const char *s) {
  for (const char *p = s; *p; p++) {
    const char *rest, *b = p;
    if (!strncmp(p, "\xf0\x9f\x92\xac", 4)) /* U+1F4AC */
      return (size_t)(p - s);
    while (b > s && b[-1] == ' ')
      b--;
    if (b > s && (strchr("|/,;", b[-1]) || (unsigned char)b[-1] >= 0x80) && *p != ' ' &&
        (line_label(p, &rest) == 2 ||
         (!strncasecmp(p, "sub", 3) && (p[3] == ' ' || p[3] == '(' || !strncasecmp(p + 3, "s ", 2)))))
      return (size_t)(p - s);
  }
  return strlen(s);
}
/* the languages of one labelled line: as any text, and its two-letter codes in either case ("pt-BR · en · es") */
static LangMask line_langs(const char *raw) {
  char l[1024];
  lower(raw, l, sizeof l);
  LangMask m = 0;
  int nl = curLangs ? NLANG : NLANG_WEB;
  for (const char *p = l; *p; p++)
    for (size_t q = 0; q < sizeof ISO2 / sizeof ISO2[0]; q++)
      if (p[0] == ISO2[q][1][0] + 32 && p[1] == ISO2[q][1][1] + 32 && listed_code(l, p)) {
        int i = lang_index(ISO2[q][0]);
        if (i >= 0 && i < nl)
          m |= LBIT(i);
      }
  blank(l, "._-[]()");
  return m | langs_in(raw, l);
}
/* the audio languages a stream names, its lines read apart (s NULL: the text as one): a line labelled audio that names
   any is all of it, a line labelled subtitles is subtitles only (*subs), the rest as before. Brazilian releases say it
   in a word: DUBLADO (already Portuguese) or LEGENDADO, the original with Portuguese subtitles, its 🇧🇷 those */
static LangMask langs_named(const Stream *s, const char *raw, const char *l, LangMask *subs) {
  LangMask aud = 0, sub = 0, m;
  int subLines = 0;
  char rest[2048];
  size_t r = 0;
  rest[0] = 0;
  const char *src[3] = { s ? (s->name[0] ? s->name : s->addon) : NULL, s ? s->title : NULL, s ? s->filename : NULL };
  for (int k = 0; k < 3; k++)
    for (const char *p = src[k]; p && *p;) {
      size_t n = strcspn(p, "\r\n");
      char line[1024];
      snprintf(line, sizeof line, "%.*s", (int)(n < sizeof line ? n : sizeof line - 1), p);
      const char *after;
      int kind = line_label(line, &after);
      if (kind == 1) {
        char part[1024];
        size_t k2 = subs_from(after);
        sub |= line_langs(after + k2);
        snprintf(part, sizeof part, "%.*s", (int)k2, after);
        aud |= line_langs(part);
      } else if (kind == 2) {
        sub |= line_langs(after);
        subLines = 1;
      }
      if (kind != 2 && r + n + 2 < sizeof rest)
        r += (size_t)snprintf(rest + r, sizeof rest - r, "%s ", line);
      p += n;
      p += strspn(p, "\r\n");
    }
  if (aud)
    m = aud; /* the addon says which */
  else if (subLines) {
    char rl[2048];
    lower(rest, rl, sizeof rl);
    blank(rl, "._-[]()");
    m = langs_in(rest, rl);
  } else
    m = langs_in(raw, l);
  int pt = lang_index("por");
  if (!aud && has_word(l, "legendado") && !has_word(l, "dublado")) {
    sub |= m & LBIT(pt);
    m &= ~LBIT(pt);
  }
  if (subs)
    *subs = sub;
  return m;
}
static int lang_index(const char *code) {
  if (code && !strcmp(code, "pob"))
    code = "por";
  for (int i = 0; i < NLANG; i++)
    if (code && !strcmp(LANG[i].code, code))
      return i;
  return -1;
}
int best_lang_known(const char *code) {
  return lang_index(code) >= 0;
}
static int is_multi(const char *l) { /* a MULTI / dual-audio release, whose tracks the text rarely lists */
  return has_word(l, "multi") || has_word(l, "dual") || strstr(l, "multi audio") != NULL;
}
/* with curLangs: 0 names the first language, 1 the second, 2 none named / English / multi, 3 only others; -1 none
   wanted (Auto audio track off) */
static int tier_of(const Stream *s, const char *raw, const char *l, LangMask *mOut, LangMask *subs) {
  int ip = lang_index(curLangs->pri), ifb = lang_index(curLangs->fb), ie = lang_index("eng");
  LangMask m = langs_named(s, raw, l, subs);
  int multi = is_multi(l);
  if (mOut)
    *mOut = m;
  if (ip < 0)
    return -1;
  if (m & LBIT(ip))
    return 0;
  if (ifb >= 0 && (m & LBIT(ifb)))
    return 1;
  if (!m || (m & LBIT(ie)) || multi)
    return 2;
  return 3;
}
static int lang_score(const Stream *s, const char *raw, const char *l) {
  int ia, is, sc = 0;
  LangMask m, sub = 0;
  if (curLangs) {
    int t = tier_of(s, raw, l, &m, &sub);
    ia = lang_index(curLangs->pri);
    is = lang_index(curLangs->subs);
    if (t == 0)
      sc += 60;
    else if (t == 1)
      sc += 30;
    else if (t == 3)
      sc -= 160;
    else if (t == 2 && m && !(m & LBIT(lang_index("eng"))))
      sc -= 20; /* multi, naming only others */
  } else {
    int ie = lang_index("eng");
    ia = lang_index(prefAudio);
    is = lang_index(prefSubs);
    if (ia < 0)
      ia = ie; /* (no audio language set: English) */
    m = langs_named(s, raw, l, &sub);
    int multi = is_multi(l);
    if (ia >= 0 && m) {
      if (m & LBIT(ia))
        sc += 60;
      else if (ie >= 0 && (m & LBIT(ie)))
        sc += 0;
      else if (multi)
        sc -= 20;
      else
        sc -= 160;
    } /* the user's audio named: first; else English (as one with none named, the original); only others named: last */
  }
  if (is >= 0 && is != ia) {
    const char *sw[] = { "vost", "vostfr", "subbed", "subs", "sub", NULL };
    int subWord = 0;
    for (int k = 0; sw[k]; k++)
      if (has_word(l, sw[k]))
        subWord = 1;
    if ((subWord && (m & LBIT(is))) || (sub & LBIT(is)))
      sc += 12; /* (a line labelled subtitles names them) */
  }
  return sc;
}
/* the source a stream's text names: REMUX 4, BluRay 3, WEB 2, HDTV 1, none 0 (l: lowered, blanked text) */
static int quality_rank(const char *l) {
  return strstr(l, "remux")                                                                           ? 4
         : (strstr(l, "bluray") || strstr(l, "blu ray") || strstr(l, "bdrip") || strstr(l, "brrip")) ? 3
         : (strstr(l, "webdl") || strstr(l, "web dl") || strstr(l, "webrip") || has_word(l, "web"))  ? 2
         : strstr(l, "hdtv")                                                                         ? 1
                                                                                                     : 0;
}
/* the highest resolution played: the panel's own, or the user's ceiling when lower */
static int ceiling_of(const TvCaps *c, const BestOrder *o) {
  int panel = c->maxRes ? c->maxRes : 1080;
  return o && o->res > 0 && o->res < panel ? o->res : panel;
}
static int is_p2p(const Stream *s) {
  return s->p2p || !strncmp(s->url, "p2p://", 6);
}
/* the three kinds of stream Autoplay tells apart: a debrid link (the addon says it is cached, or its label does; the
   service delivers it over HTTPS all the same), any other direct http(s) link, and a swarm (P2P) */
int best_stream_kind(const Stream *s) {
  if (is_p2p(s))
    return BEST_K_P2P;
  return s->cache == STREAM_CACHE_READY || s->debridVerified ? BEST_K_DEBRID : BEST_K_DIRECT;
}
/* Stream type (Settings > Autoplay, BestOrder.stype): the kinds from best to worst, and whether P2P is left out.
   0 Debrid, Direct, P2P; 1 the same without P2P; 2 P2P, Debrid, Direct; 3 Direct, Debrid, P2P; 4 Debrid, P2P, Direct;
   5 Direct, P2P, Debrid; 6 P2P, Direct, Debrid; 7 Direct, Debrid without P2P */
static const signed char KIND_RANK[8][3] = { { 2, 1, 0 }, { 2, 1, 0 }, { 1, 0, 2 }, { 1, 2, 0 },
                                             { 2, 0, 1 }, { 0, 2, 1 }, { 0, 1, 2 }, { 1, 2, 0 } };
/* the store's "prefStreamType" as BestOrder.stype: both, debrid (never P2P), p2p, direct, debridp2p, directp2p,
   p2pdirect, nop2pdirect; unknown or unset: 0 */
int best_stype_parse(const char *v) {
  static const char *const ID[8] = { "both",      "debrid",    "p2p",       "direct",
                                     "debridp2p", "directp2p", "p2pdirect", "nop2pdirect" };
  for (int i = 0; v && i < 8; i++)
    if (!strcmp(v, ID[i]))
      return i;
  return 0;
}
static int stype_of(const BestOrder *o) {
  return o && o->stype > 0 && o->stype < 8 ? o->stype : 0;
}
static int kind_rank(const BestOrder *o, const Stream *s) { /* 2 first, 0 last */
  return KIND_RANK[stype_of(o)][best_stream_kind(s)];
}
static int stype_no_p2p(const BestOrder *o) {
  return stype_of(o) == 1 || stype_of(o) == 7;
}
static int stype_first(const BestOrder *o) { /* the kind comes before the resolution (the picture ranking) */
  return stype_of(o) >= 2;
}
static unsigned qmask_of(const BestOrder *o) {
  unsigned m = o ? o->qmask & 15u : 0;
  return m ? m : 15u;
}
/* 1 when the stream's source is a ticked type, or none is named */
static int qok_of(const BestRate *r, unsigned m) {
  return r->rank < 1 || r->rank > 4 || ((m >> (4 - r->rank)) & 1u);
}
const char *best_source_of(const char *label) {
  char t[2048];
  lower(label ? label : "", t, sizeof t);
  blank(t, "._-[]()");
  static const char *const N[] = { "", "HDTV", "WEB", "Blu-ray", "REMUX" };
  return N[quality_rank(t)];
}
static int rate(const Stream *s, const TvCaps *c, double mbps, double dur, BestRate *o, int *resOut) {
  char t[2048], l[2048];
  best_stream_info(s, t, sizeof t);
  lower(t, l, sizeof l);
  blank(l, "._-[]()");
  int p2p = s->p2p;
  static const char *CAM[] = { "cam", "camrip",   "hdcam", "ts",       "hdts",  "telesync",
                               "tc",  "telecine", "scr",   "screener", "dvdscr" };
  for (size_t i = 0; i < sizeof CAM / sizeof CAM[0]; i++)
    if (has_word(l, CAM[i]))
      return 0;
  if (!p2p) {
    char nt[1100], raw[1100];
    snprintf(raw, sizeof raw, "%s %s", s->name, s->title);
    lower(raw, nt, sizeof nt); /* debrid, not in the cloud yet */
    if (strstr(nt, "download]") || strstr(nt, "uncached") || strstr(nt, "needs to download") ||
        strstr(nt, "\xe2\x8f\xb3"))
      return 0;
  }
  int sd = p2p ? seeds_of(t) : -1;
  if (p2p && sd >= 0 && sd < 8 && !s->picked)
    return 0; /* a P2P stream needs a healthy swarm: a thin one stalls (one picked by hand is the viewer's choice) */
  const char *rl = best_res_of(t);
  int r = res_n(rl), rr = r ? r : 720;
  char hd[32], au[32], a0[32];
  best_hdr_of(t, hd, sizeof hd);
  best_audio_of(t, au, sizeof au);
  snprintf(a0, sizeof a0, "%s", au);
  {
    char *sp = strchr(a0, ' ');
    if (sp)
      *sp = 0;
  }
  if (r > ceiling_of(c, curOrd))
    return 0; /* above the panel's resolution (or the ceiling the user set): left out */
  double sc = by_res(rr, 400, 340, 300, 200, 80);
  if (!r)
    sc -= 40;
  int qrank = quality_rank(l);
  static const int QSC[] = { 0, 4, 20, 24, 30 };
  sc += QSC[qrank];
  if (hd[0])
    sc += c->hdr ? 12 : -10;
  int dv = dv_named(l), hdrBase = hdr_base_named(l);
  int weak = dv && !c->dv && !hdrBase;
  int hdr10First =
      c->dv && c->hdr && best_dv_prefer(); /* (the setting: HDR10 streams stand where Dolby Vision ones did;
                                              only on a display that reports HDR10 too: else DV stays first) */
  if (dv)
    sc += c->dv ? (hdr10First ? 0 : 20) : (hdrBase ? -5 : -30); /* the TV's own Dolby Vision first; without it the HDR
                                                                   base plays */
  else if (hdr10First && hdrBase)
    sc += 20;
  int dm = best_dts_mode(), dts = dm != 2 && strstr(au, "DTS") != NULL,
      thd = !best_truehd_mode() && strstr(au, "TrueHD") != NULL, /* (TrueHD: Off, as DTS, is the TV's own) */
      cdts = dm == 1
                 ? 0
                 : c->dts; /* DTS: Off, neither favoured nor avoided; Convert, it will be; Auto, what was found out */
  int dd = !dts && !thd &&
           ((!strcmp(a0, "EAC3") && c->noeac3) ||
            (!strcmp(a0, "AC3") && c->noac3)); /* Dolby Digital (Plus) on a device without it (some Android ones) */
  int mute =
      ((dts && !cdts && dm != 1) || (thd && !c->truehd) || dd) &&
      !other_audio(
          l); /* nothing else named: the sound is the one this TV can't decode (DTS set to Convert: it will be) */
  if ((dts && cdts) || (thd && c->truehd))
    sc += 16; /* the TV decodes the special track: the best sound it can give */
  else if (dts || thd || dd) {
    sc -= 45; /* the file's other tracks have to stand in */
    weak = 1;
  } else if (!strcmp(a0, "EAC3"))
    sc += 14;
  else if (!strcmp(a0, "AC3"))
    sc += 12;
  else if (!strcmp(a0, "AAC"))
    sc += 8;
  else if (!strcmp(a0, "Opus") || !strcmp(a0, "FLAC"))
    sc -= 15;
  if (strstr(au, "Atmos"))
    sc += 6;
  if (has_word(l, "av1") && !c->av1) {
    sc -= 200; /* nothing to fall back to: the picture won't decode */
    weak = 1;
  }
  sc += lang_score(s, t, l); /* the user's languages (settings) */
  /* by the file's bytes when they are known, so two files compare as they are, however their texts count a GB */
  double mb = isfinite(s->size) && s->size > 0 && s->size < 1e14 ? s->size / 1e6 : size_mb(t);
  if (!isfinite(mb) || mb < 0 || mb > 1e8)
    mb = 0; /* a size no file has (a label's "99999999999 GB" too): none */
  double need = mb > 0 ? mb * 8 / (dur * 60) : by_res(rr, 22, 12, 8, 4, 2);
  if (mb > 0)
    sc += fmin(18, need / by_res(rr, 20, 10, 6, 3, 1.5) * 8); /* more bitrate for the same picture: better */
  double line = mbps ? mbps : (p2p ? 40 : 100),
         cap = p2p ? fmin(line, sd > 0 ? 2 + sd * 1.5 : 4) : line; /* a swarm gives roughly 1.5 Mbps a seed */
  sc +=
      p2p ? (sd < 0 ? -80 : fmin(45, 7 * log(sd + 1) / M_LN2) - 35) : 40; /* seeds unknown: its health can't be told */
  if (!o)
    return 1;
  o->s = s;
  o->sc = sc;
  o->need = need;
  o->cap = cap;
  o->mute = mute;
  o->res = r;
  o->weak = weak;
  o->noPicture = has_word(l, "av1") && !c->av1;
  o->sized = mb > 0;
  o->tier = curLangs ? tier_of(s, t, l, NULL, NULL) : -1;
  o->rank = qrank;
  o->place = 0;
  if (resOut)
    *resOut = r;
  /* the summary: "4K  ·  DV HDR10  ·  EAC3 Atmos 5.1  ·  29.3 GB  ·  484 seeds" */
  char parts[5][48];
  int np = 0;
  if (*rl)
    snprintf(parts[np++], 48, "%s", rl);
  if (hd[0]) {
    char h2[32];
    size_t k = 0;
    for (const char *p = hd; *p && k + 1 < sizeof h2;) {
      if (!strncmp(p, " \xc2\xb7 ", 4)) {
        h2[k++] = ' ';
        p += 4;
      } else
        h2[k++] = *p++;
    }
    h2[k] = 0;
    snprintf(parts[np++], 48, "%s", h2);
  }
  if (au[0])
    snprintf(parts[np++], 48, "%s", au);
  if (mb)
    mb = file_mb(s->size, t); /* (as the list says it) */
  if (mb) {
    if (mb >= 1024) {
      char f[32];
      to_fixed1(mb / 1024, f, sizeof f);
      snprintf(parts[np++], 48, "%s GB", f);
    } else
      snprintf(parts[np++], 48, "%.0f MB", floor(mb + 0.5));
  }
  if (p2p) {
    if (sd >= 0) {
      char n[16];
      snprintf(n, sizeof n, "%d", sd);
      snprintf(parts[np++], 48, "%s", T1("{n} seeds", "n", n));
    }
  } else
    snprintf(parts[np++], 48, "%s", T("Direct"));
  size_t k = 0;
  o->sum[0] = 0;
  for (int i = 0; i < np; i++)
    k += snprintf(o->sum + k, k < sizeof o->sum ? sizeof o->sum - k : 0, "%s%s", i ? "  \xc2\xb7  " : "", parts[i]);
  return 1;
}
static const TvCaps FALLBACK = { 1080, 0, 0, 0, 0, 0 };
/* c NULL: the kept caps, else a 1080p panel (a caller asking only for the summary line); mbps < 0: the measured speed
 */
int best_rate(const Stream *s, const TvCaps *c, double mbps, double durMin, BestRate *out) {
  if (!c)
    c = best_caps();
  if (!c)
    c = &FALLBACK;
  if (mbps < 0)
    mbps = best_net_mbps();
  const BestOrder *was = curOrd;
  BestOrder prefs;
  if (!curOrd) { /* the setting as it is now (the ceiling) */
    best_order_load(&prefs);
    curOrd = &prefs;
  }
  int ok = rate(s, c, mbps, durMin, out, NULL);
  curOrd = was;
  return ok;
}
/* "The line carries it": a debrid / http file of a known size needs the line to give 2.5 times its average bitrate
   (its size over the running time). Its peaks run well above the average (a Blu-ray remux's reach twice it), and the
   speed was measured on three connections to a nearby server, where the player pulls one from the debrid host, often
   far away: on 80-100 Mbps a 50-60 GB film buffered with the 1.3 used before. A P2P stream keeps 1.3: a swarm's cap
   is already a guess from its seeds (see rate), and a p2p:// address an addon gave as its url (no P2P flag: rate caps
   it by the line, as a direct stream) is played by the swarm all the same. So does a stream whose size is not named
   (its need is a guess from the resolution). An estimate, not a promise: the line is the one measured when the setting
   was switched on (before any test, 100 Mbps; 40 for a flagged swarm) */
#define FIT_DIRECT 2.5
#define FIT_GUESS 1.3
static int fits_line(const BestRate *r) {
  return r->need * (is_p2p(r->s) || !r->sized ? FIT_GUESS : FIT_DIRECT) <= r->cap;
}
/* Picture mode: a stream the line should carry (fits_line) first; then the preferences (pref_cmp: an unticked source
   type last, a P2P stream first when P2P is preferred), the highest resolution (never above the panel's or the
   ceiling set), sound that plays here, and the score. When neither fits, the same preferences, resolution and sound,
   then the lighter one (the lower average bitrate), then the score. Ties keep the addon order. */
/* the preferences' place in the ranking, right after "fits the line": a source type the user unticked loses (1 the
   candidate wins, -1 loses, 0 level); with p2p set (and p2pFirst) a P2P stream beats a direct one. Defaults: 0 */
static int pref_cmp(const BestRate *a, const BestRate *b, const BestOrder *ord, int p2pFirst) {
  unsigned m = qmask_of(ord);
  if (m != 15u) {
    int qa = qok_of(a, m), qb = qok_of(b, m);
    if (qa != qb)
      return qa > qb ? 1 : -1;
  }
  if (p2pFirst && stype_first(ord)) {
    int ka = kind_rank(ord, a->s), kb = kind_rank(ord, b->s);
    if (ka != kb)
      return ka > kb ? 1 : -1;
  }
  return 0;
}
static int better_rate(const BestRate *candidate, const BestRate *best, const BestOrder *ord) {
  if (!best->s)
    return 1;
  int fits = fits_line(candidate);
  int bestFits = fits_line(best);
  if (fits != bestFits)
    return fits;
  int pd = pref_cmp(candidate, best, ord, 1);
  if (pd)
    return pd > 0;
  if (candidate->res != best->res)
    return candidate->res > best->res;
  if (candidate->mute != best->mute)
    return candidate->mute < best->mute;
  if (!fits && candidate->need != best->need)
    return candidate->need < best->need;
  return candidate->sc > best->sc;
}
/* ---- the ranking order ---- */
static const char *const CRIT[BEST_C_N] = { "lang", "res", "quality", "size", "direct", "addon" };
static const int CRIT_DEFAULT[BEST_C_N] = { BEST_C_RES,    BEST_C_LANG,   BEST_C_QUALITY,
                                            BEST_C_SIZE,   BEST_C_DIRECT, BEST_C_ADDON };
int best_crit_count(void) {
  return BEST_C_N;
}
const char *best_crit_id(int c) {
  return c >= 0 && c < BEST_C_N ? CRIT[c] : "";
}
void best_order_format(const BestOrder *o, char *out, size_t cap) {
  size_t n = 0;
  if (!out || !cap)
    return;
  out[0] = 0;
  for (int i = 0; o && i < o->n; i++) {
    int w = snprintf(out + n, cap - n, "%s%s", i ? "," : "", best_crit_id(o->c[i]));
    if (w < 0 || (size_t)w >= cap - n)
      break;
    n += (size_t)w;
  }
}
void best_order_parse(const char *list, BestOrder *o) {
  int seen[BEST_C_N] = { 0 };
  memset(o, 0, sizeof *o);
  for (const char *p = list ? list : ""; *p;) {
    while (*p == ',' || *p == ' ')
      p++;
    const char *e = p;
    while (*e && *e != ',')
      e++;
    size_t len = (size_t)(e - p);
    while (len && p[len - 1] == ' ')
      len--;
    for (int i = 0; i < BEST_C_N; i++)
      if (strlen(CRIT[i]) == len && !strncasecmp(p, CRIT[i], len) && !seen[i]) {
        seen[i] = 1;
        o->c[o->n++] = i;
        break;
      }
    p = *e ? e + 1 : e;
  }
  for (int i = 0; i < BEST_C_N; i++)
    if (!seen[CRIT_DEFAULT[i]])
      o->c[o->n++] = CRIT_DEFAULT[i];
}
void best_order_for(const char *rank, const char *list, BestOrder *o) {
  if (rank && !strcmp(rank, "lang")) {
    best_order_parse("lang,res,quality,size,direct,addon", o);
  } else if (rank && !strcmp(rank, "custom")) {
    best_order_parse(list, o);
  } else {
    memset(o, 0, sizeof *o);
    o->picture = 1;
    return;
  }
}
#ifdef SB_BEST_PURE
static BestOrder testOrder = { 1, 0, { 0 } };
void best_set_order(const BestOrder *o) {
  if (o)
    testOrder = *o;
  else
    best_order_for("picture", "", &testOrder);
}
void best_order_load(BestOrder *o) {
  *o = testOrder;
}
static int testDvPrefer;
void best_set_dv_prefer(int on) {
  testDvPrefer = on;
}
int best_dv_prefer(void) {
  return testDvPrefer;
}
#endif
/* -1 the candidate loses on this criterion, 1 it wins, 0 they are level (or the criterion cannot tell) */
static int cmp_criterion(int k, const BestRate *a, const BestRate *b, const BestOrder *ord) {
  int d = 0;
  switch (k) {
  case BEST_C_LANG:
    if (a->tier < 0 || b->tier < 0)
      return 0; /* no language wanted (Auto audio track off): nothing to order by */
    d = b->tier - a->tier;
    break;
  case BEST_C_RES:
    d = (a->res ? a->res : 720) - (b->res ? b->res : 720);
    break;
  case BEST_C_QUALITY:
    d = a->rank - b->rank;
    break;
  case BEST_C_SIZE:
    if (a->sized != b->sized)
      d = a->sized - b->sized;
    else if (a->sized)
      d = a->need > b->need ? 1 : a->need < b->need ? -1 : 0;
    break;
  case BEST_C_DIRECT:
    d = kind_rank(ord, a->s) - kind_rank(ord, b->s);
    break;
  case BEST_C_ADDON:
    d = b->place - a->place;
    break;
  }
  return d > 0 ? 1 : d < 0 ? -1 : 0;
}
/* The same rules as better_rate, with the user's order: a stream the line carries first (locked), then each criterion
   in turn, sound that plays here (mute) and a picture that plays here (weak) right after the resolution (or before
   the first criterion that is not the language or the resolution, so size and quality never rank an unplayable one
   first); then, when
   none fits, the lighter one, then the score; a tie keeps the earlier stream. When the language is the FIRST
   criterion, "fits the line" is not locked first: the language comes, then the fit, then the rest (a stream in the
   wanted language that does not fit still beats another language that does) */
static int better_ord(const BestRate *candidate, const BestRate *best, const BestOrder *ord) {
  if (!best->s)
    return 1;
  int fits = fits_line(candidate);
  int bestFits = fits_line(best);
  int langFirst = ord->n > 0 && ord->c[0] == BEST_C_LANG;
  if (!langFirst && fits != bestFits)
    return fits;
  if (!langFirst) {
    int pd = pref_cmp(candidate, best, ord, 0);
    if (pd)
      return pd > 0;
  }
  int playDone = 0;
  for (int i = 0; i < ord->n; i++) {
    int k = ord->c[i];
    if (!playDone && k != BEST_C_LANG && k != BEST_C_RES) { /* size, quality... never before the playable one */
      playDone = 1;
      if (candidate->mute != best->mute)
        return candidate->mute < best->mute;
      if (candidate->weak != best->weak)
        return candidate->weak < best->weak;
    }
    int d = cmp_criterion(k, candidate, best, ord);
    if (d)
      return d > 0;
    if (i == 0 && langFirst) {
      if (fits != bestFits)
        return fits;
      int pd = pref_cmp(candidate, best, ord, 0);
      if (pd)
        return pd > 0;
    }
    if (k == BEST_C_RES) {
      playDone = 1;
      if (candidate->mute != best->mute)
        return candidate->mute < best->mute;
      if (candidate->weak != best->weak)
        return candidate->weak < best->weak;
    }
  }
  if (!playDone) {
    if (candidate->mute != best->mute)
      return candidate->mute < best->mute;
    if (candidate->weak != best->weak)
      return candidate->weak < best->weak;
  }
  if (!fits && candidate->need != best->need)
    return candidate->need < best->need;
  return candidate->sc > best->sc;
}
static int better_by(const BestRate *candidate, const BestRate *best, const BestOrder *ord) {
  return !ord || ord->picture || !ord->n ? better_rate(candidate, best, ord) : better_ord(candidate, best, ord);
}
/* the addons' installations in the viewer's order, for the pick running (none: every stream has place 0) */
static const unsigned long long *curPrio;
static int nCurPrio;
static int prio_at(const unsigned long long *prio, int n, unsigned long long key) {
  int i = 0;
  while (i < n && prio[i] != key)
    i++;
  return i;
}
static const Stream *pick_ord(const Stream *const *list, int n, double durMin, const TvCaps *c, double mbps,
                              BestRate *out, const BestOrder *ord) {
  if (!c) {
    c = best_caps();
    if (!c)
      c = &FALLBACK;
  }
  if (mbps < 0)
    mbps = best_net_mbps();
  if (durMin <= 0)
    durMin = 100;
  BestRate best = { 0 }, candidate;
  const BestOrder *wasOrd = curOrd;
  curOrd = ord;
  for (int i = 0; i < n; i++)
    if (list[i] && list[i]->url[0] && !(stype_no_p2p(ord) && is_p2p(list[i])) &&
        rate(list[i], c, mbps, durMin, &candidate, NULL)) {
      candidate.place = prio_at(curPrio, nCurPrio, list[i]->addonKey);
      if (better_by(&candidate, &best, ord))
        best = candidate;
    }
  curOrd = wasOrd;
  if (best.s && out)
    *out = best;
  return best.s;
}
const Stream *best_pick(const Stream *const *list, int n, double durMin, const TvCaps *c, double mbps, BestRate *out) {
  return pick_ord(list, n, durMin, c, mbps, out, NULL);
}
const Stream *best_pick_o(const Stream *const *list, int n, double durMin, const TvCaps *c, double mbps, BestRate *out,
                          const BestLangs *langs, const BestOrder *ord) {
  const BestLangs *was = curLangs;
  curLangs = langs;
  const Stream *s = pick_ord(list, n, durMin, c, mbps, out, ord);
  curLangs = was;
  return s;
}
const Stream *best_pick_l(const Stream *const *list, int n, double durMin, const TvCaps *c, double mbps, BestRate *out,
                          const BestLangs *langs) {
  BestOrder ord;
  best_order_load(&ord); /* the setting as it is now */
#ifndef SB_BEST_PURE
  unsigned long long prio[ADDONS_MAX];
  if (!ord.picture)
    nCurPrio = sb_addon_prio_keys(prio, ADDONS_MAX);
  curPrio = prio;
#endif
  const Stream *s = best_pick_o(list, n, durMin, c, mbps, out, langs, &ord);
  nCurPrio = 0;
  curPrio = NULL;
  return s;
}
void best_first_reset(BestFirst *f) {
  memset(f, 0, sizeof *f);
}
void best_first_answered(BestFirst *f, int idx) {
  if (idx >= 0 && idx < BEST_FIRST_ADDONS)
    f->ans[idx] = 1;
}
void best_first_offer(BestFirst *f, const Stream *items, int n, int gi, int (*ok)(const Stream *)) {
  best_first_answered(f, gi);
  for (int i = 0; i < n; i++) {
    if (!items[i].url[0] || (ok && !ok(&items[i])))
      continue;
    if (!f->have || gi < f->at) { /* (strictly lower: on a tie the earlier one stays) */
      f->pick = items[i];
      f->have = 1;
      f->at = gi;
    }
    break;
  }
}
const Stream *best_first_ready(const BestFirst *f, int waitedOut, int *at) {
  if (!f->have)
    return NULL;
  for (int g = 0; !waitedOut && g < f->at && g < BEST_FIRST_ADDONS; g++)
    if (!f->ans[g])
      return NULL;
  if (at)
    *at = f->at;
  return &f->pick;
}
/* the audio languages a stream's text names (l: its lowercased, blanked text); curLangs decides the reading of audio
   words: a set one reads strictly (see langs_named) */
static LangMask audio_named(const Stream *s, const BestLangs *reading, char *l, size_t cap, int *tierOut) {
  char t[2048];
  best_stream_info(s, t, sizeof t);
  lower(t, l, cap);
  blank(l, "._-[]()");
  const BestLangs *was = curLangs;
  curLangs = reading;
  LangMask m = 0;
  if (tierOut)
    *tierOut = tier_of(s, t, l, &m, NULL);
  else
    m = langs_named(s, t, l, NULL);
  curLangs = was;
  return m;
}
int best_lang_tier(const Stream *s, const BestLangs *langs) {
  if (!s || !langs || !langs->pri[0])
    return 2;
  char l[2048];
  int r;
  audio_named(s, langs, l, sizeof l, &r);
  return r < 0 ? 2 : r;
}
/* ---- Sources in these languages only (Settings > Playback): a stream is hidden only when its text clearly names an
   audio language and none of the chosen ones. Left in: a stream naming none (the original, whatever it is), one that
   names a chosen language (also with others: "Spanish English"), and any MULTI / dual-audio release, whose tracks the
   text rarely lists. Subtitles never count: "ENG SUB ESP" names English audio and is hidden for Spanish only. Codes
   this reader does not know are ignored; with none known nothing is hidden */
int best_audio_hidden(const Stream *s, const char *const *codes, int n) {
  LangMask want = 0;
  for (int i = 0; s && i < n; i++) {
    int k = lang_index(codes[i]);
    if (k >= 0)
      want |= LBIT(k);
  }
  if (!want)
    return 0;
  static const BestLangs strict = { "eng", "", "" }; /* any set languages turn on the strict reading of audio words */
  char l[2048];
  LangMask m = audio_named(s, &strict, l, sizeof l, NULL);
  return m && !(m & want) && !is_multi(l);
}
int best_src_tier(const Stream *s, const BestLangs *langs, int showAll) {
#ifndef SB_BEST_PURE
  if (!showAll && best_stream_hidden(s))
    return BEST_TIER_HIDDEN;
#else
  (void)showAll;
#endif
  return best_lang_tier(s, langs);
}
int best_tiers_hidden(const signed char *tier, int n) {
  int h = 0;
  for (int i = 0; i < n; i++)
    h += tier[i] == BEST_TIER_HIDDEN;
  return h;
}
#ifndef SB_BEST_PURE
/* the chosen languages from the store ("streamOnlyLangs" while "streamOnly" is "custom"); the count, 0 = no filter */
static int only_codes(const char *out[16], char sig[96]) {
  int n = 0;
  size_t k = 0;
  if (sig)
    sig[0] = 0;
  if (strcmp(store_get("streamOnly", "all"), "custom"))
    return 0;
  const cJSON *list = store_node("streamOnlyLangs"), *e;
  cJSON_ArrayForEach(e, (cJSON_IsArray(list) ? list : NULL)) {
    if (!cJSON_IsString(e) || !e->valuestring[0] || n >= 16 || !best_lang_known(e->valuestring))
      continue; /* (a code saved before the picker listed only the known ones filters nothing: it is skipped) */
    out[n++] = e->valuestring;
    if (sig)
      if (k < 95) { /* snprintf returns what it wanted to write: past the end, 96 - k would wrap around */
        size_t w = (size_t)snprintf(sig + k, 96 - k, "%s%s", k ? "," : "", e->valuestring);
        k = k + w < 95 ? k + w : 95;
      }
  }
  return n;
}
int best_only_langs_on(void) {
  const char *c[16];
  return only_codes(c, NULL) > 0;
}
void best_only_langs_sig(char sig[96]) {
  const char *c[16];
  only_codes(c, sig);
}
int best_stream_hidden(const Stream *s) {
  const char *c[16];
  int n = only_codes(c, NULL);
  return n > 0 && best_audio_hidden(s, c, n);
}
/* drops from items (n of them, kept in order) what the setting hides, except those keep() says to keep; the new count */
int best_hide_filter(Stream *items, int n, int (*keep)(const Stream *)) {
  const char *c[16];
  int cnt = only_codes(c, NULL), k = 0;
  if (cnt <= 0)
    return n;
  for (int i = 0; i < n; i++)
    if (!best_audio_hidden(&items[i], c, cnt) || (keep && keep(&items[i])))
      items[k++] = items[i];
  return k;
}
#endif
int best_langs_eq(const BestLangs *a, const BestLangs *b) {
  return !strcmp(a->pri, b->pri) && !strcmp(a->fb, b->fb) && !strcmp(a->subs, b->subs);
}
/* What an early pick has to be (see decide). Each test is the pick's own: the first tier of best_pick (res == the
   panel's), its "fits the line" rule (fits_line, here with a measured line), its mute / stand-in flags and its
   language tier 0. P2P is left out: a debrid stream scores +40 where a swarm reaches +10, so a slow debrid addon would
   probably have a better one. So are YouTube entries (not an http(s) address), debrid files still being prepared, and
   a stream whose size is not named (its need is only a guess from the resolution). Subtitles are not asked for: they
   only nudge the score (+12) of a stream whose audio is not the wanted one */
static int ideal_ord(const BestRate *r, const TvCaps *c, double mbps, const BestLangs *langs, const BestOrder *ord) {
  if (!r || !r->s || !c || !isfinite(mbps) || mbps <= 0)
    return 0;
  if (r->res != ceiling_of(c, ord) || r->s->p2p || !qok_of(r, qmask_of(ord)))
    return 0; /* (the user's ceiling is the "panel" here) */
  if (stype_first(ord) && kind_rank(ord, r->s) != 2)
    return 0; /* another kind of stream is wanted first (with P2P first nothing is ever ideal): a later one may be it */
  if (strncmp(r->s->url, "http://", 7) && strncmp(r->s->url, "https://", 8))
    return 0;
  if (r->s->cache == STREAM_CACHE_PENDING || !r->sized)
    return 0;
  if (r->mute || r->weak || !fits_line(r))
    return 0;
  return !langs || !langs->pri[0] || best_lang_tier(r->s, langs) == 0;
}
int best_pick_is_ideal(const BestRate *r, const TvCaps *c, double mbps, const BestLangs *langs) {
  BestOrder o;
  best_order_load(&o);
  return ideal_ord(r, c, mbps, langs, &o);
}
int best_pref_res(void) {
  BestOrder o;
  best_order_load(&o);
  if (o.res <= 0)
    return 0;
  const TvCaps *c = best_caps();
  return ceiling_of(c ? c : &FALLBACK, &o);
}
unsigned best_pref_quality_mask(void) {
  BestOrder o;
  best_order_load(&o);
  return qmask_of(&o);
}
int best_pref_stream_type(void) {
  BestOrder o;
  best_order_load(&o);
  return stype_of(&o);
}
void best_badge(const BestRate *r, const BestLangs *langs, char *out, size_t cap) {
  if (!out || !cap)
    return;
  out[0] = 0;
  if (!r || !r->s)
    return;
  char t[2048], tmp[64];
  const char *parts[4];
  int np = 0;
  best_stream_info(r->s, t, sizeof t);
  if (langs && langs->pri[0]) {
    int tier = best_lang_tier(r->s, langs);
    const char *code = tier == 0 ? langs->pri : tier == 1 ? langs->fb : "";
    if (code[0]) {
#ifndef SB_BEST_PURE
      const char *nm = subs_lang_name(code);
      snprintf(tmp, sizeof tmp, "%s", nm ? T(nm) : code);
#else
      snprintf(tmp, sizeof tmp, "%s", code);
#endif
      parts[np++] = tmp;
    }
  }
  const char *res = best_res_of(t), *src = best_source_of(t);
  if (*res)
    parts[np++] = res;
  if (*src)
    parts[np++] = src;
  int kind = best_stream_kind(r->s);
  parts[np++] = kind == BEST_K_P2P ? T("P2P") : kind == BEST_K_DEBRID ? T("Debrid") : T("Direct");
  size_t k = 0;
  for (int i = 0; i < np && k + 1 < cap; i++) {
    int w = snprintf(out + k, cap - k, "%s%s", i ? " \xc2\xb7 " : "", parts[i]);
    if (w < 0 || (size_t)w >= cap - k)
      break;
    k += (size_t)w;
  }
}

/* ---- a row's tags ---------------------------------------------------------------------------------- */
/* skips what addons put before a name: spaces, dashes, brackets, and symbols and emoji (✎ ▣ 🎬, their variation
   selectors and zero-width joiners), none of which every font draws */
static const char *skip_marks(const char *p) {
  for (;;) {
    const unsigned char *u = (const unsigned char *)p;
    if (*u == ' ' || *u == '-' || *u == '_' || *u == '.' || *u == '|' || *u == '\n')
      p++;
    else if (u[0] == 0xf0 && u[1] == 0x9f && u[2] && u[3]) /* a field cut inside an emoji: never over its terminator */
      p += 4;
    else if (u[0] == 0xe2 && u[1] >= 0x80 && u[1] <= 0xaf && u[2])
      p += 3; /* U+2000 to U+2BFF: punctuation, arrows, symbols, dingbats, stars */
    else if (u[0] == 0xef && u[1] == 0xb8 && u[2])
      p += 3; /* a variation selector */
    else if (u[0] == 0xe3 && u[1] == 0x80 && u[2] >= 0x88 && u[2] <= 0x91)
      p += 3; /* 〈 〉 and such brackets */
    else
      return p;
  }
}
/* "Clayface.2026.2160p.AMZN.WEB-DL.DDP5.1.HDR.H.265-CHORTLE.mkv" read as "2026 2160p AMZN WEB-DL DDP5.1 HDR H 265-
   CHORTLE": the title the page already shows is cut off the front, the extension and the dots go */
static void tidy_release(const char *src, const char *title, char *out, size_t cap) {
  char b[300];
  size_t o = 0;
  const char *p = skip_marks(src);
  for (; *p && *p != '\n' && o + 1 < sizeof b; p++) {
    unsigned char c = (unsigned char)*p;
    if (c == '.' || c == '_')
      b[o++] = (p > src && is_dig((unsigned char)p[-1]) && is_dig((unsigned char)p[1]) &&
                !is_dig((unsigned char)p[2]) && (p - 1 == src || !is_dig((unsigned char)p[-2])))
                   ? '.'
                   : ' '; /* "5.1" keeps its dot */
    else if ((c == 0xf0 || c == 0xe2 || c == 0xef || c == 0xe3) && skip_marks(p) != p) {
      p = skip_marks(p) - 1; /* a symbol in the middle: a space instead */
      b[o++] = ' ';
    } else
      b[o++] = (char)c;
  }
  b[o] = 0;
  static const char *const EXT[] = { " mkv", " mp4", " avi", " m4v", " ts", " webm", " mov" };
  for (size_t i = 0; i < sizeof EXT / sizeof EXT[0]; i++) {
    size_t n = strlen(EXT[i]);
    if (o > n && !strcasecmp(b + o - n, EXT[i])) {
      o -= n;
      b[o] = 0;
      break;
    }
  }
  const char *r = b;
  if (title && *title) { /* the title's letters and digits, in order, are the start of the name: drop them */
    const char *t = title, *q = b;
    for (;;) {
      while (*t && !isalnum((unsigned char)*t))
        t++;
      if (!*t)
        break;
      while (*q && !isalnum((unsigned char)*q))
        q++;
      if (!*q || tolower((unsigned char)*t) != tolower((unsigned char)*q))
        break;
      t++;
      q++;
    }
    if (!*t) {
      while (*q == ' ' || *q == '-')
        q++;
      if (*q)
        r = q;
    }
  }
  char yr[300];
  if (r[0] == '(' && is_dig((unsigned char)r[1]) && is_dig((unsigned char)r[2]) && is_dig((unsigned char)r[3]) &&
      is_dig((unsigned char)r[4]) && r[5] == ')') { /* "(2026)" as "2026" */
    snprintf(yr, sizeof yr, "%.4s%s", r + 1, r + 6);
    r = yr;
  }
  size_t k = 0;
  int sp = 1;
  for (; *r && k + 1 < cap; r++) {
    if (*r == ' ') {
      if (!sp)
        out[k++] = ' ';
      sp = 1;
    } else {
      out[k++] = *r;
      sp = 0;
    }
  }
  while (k && out[k - 1] == ' ')
    k--;
  out[k] = 0;
}
static const char *codec_of(const char *l) {
  if (has_word(l, "av1"))
    return "AV1";
  if (has_word(l, "hevc") || has_word(l, "x265") || has_word(l, "h265") || strstr(l, "h 265") || has_word(l, "h.265"))
    return "HEVC";
  if (has_word(l, "avc") || has_word(l, "x264") || has_word(l, "h264") || strstr(l, "h 264") || has_word(l, "h.264"))
    return "AVC";
  return "";
}
void best_stream_tags(const Stream *s, const BestLangs *langs, const char *title, StreamTags *o) {
  memset(o, 0, sizeof *o);
  o->seeds = -1;
  if (!s)
    return;
  char t[2048], l[2048];
  best_stream_info(s, t, sizeof t);
  lower(t, l, sizeof l);
  const char *r = best_res_of(t);
  snprintf(o->res, sizeof o->res, "%s", r);
  best_hdr_of(t, o->hdr, sizeof o->hdr);
  best_audio_of(t, o->audio, sizeof o->audio);
  snprintf(o->source, sizeof o->source, "%s", best_source_of(t));
  char b[2048];
  snprintf(b, sizeof b, "%s", l);
  blank(b, "._-[]()");
  snprintf(o->codec, sizeof o->codec, "%s", codec_of(b));
  double mb = file_mb(s->size, t);
  o->sizeMB = isfinite(mb) && mb > 0 && mb <= 1e8 ? mb : 0;
  o->seeds = seeds_of(t);
  /* the audio languages named, the user's first (those only as subtitles are left out by langs_named) */
  static const BestLangs none;
  const BestLangs *was = curLangs;
  curLangs = langs ? langs : &none;
  LangMask m = langs_named(s, t, b, NULL);
  curLangs = was;
  int first[2] = { langs ? lang_index(langs->pri) : -1, langs ? lang_index(langs->fb) : -1 }, n = 0, total = 0;
  for (int i = 0; i < NLANG; i++)
    total += (m >> i) & 1;
  o->multi = has_word(b, "multi") || has_word(b, "dual") || strstr(b, "multi audio") != NULL;
  size_t k = 0;
  for (int pass = 0; pass < 3 && n < 3; pass++)
    for (int i = 0; i < NLANG && n < 3; i++) {
      if (!((m >> i) & 1))
        continue;
      int rank = i == first[0] ? 0 : i == first[1] ? 1 : 2;
      if (rank != pass)
        continue;
      for (size_t q = 0; q < sizeof ISO2 / sizeof ISO2[0]; q++)
        if (!strcmp(ISO2[q][0], LANG[i].code)) {
          k += (size_t)snprintf(o->langs + k, sizeof o->langs - k, "%s%s", n ? " \xc2\xb7 " : "", ISO2[q][1]);
          n++;
          break;
        }
    }
  if (total > n)
    snprintf(o->langs + k, sizeof o->langs - k, " +%d", total - n);
  const char *name = s->filename[0] ? s->filename : s->title[0] ? s->title : s->name;
  tidy_release(name, title, o->release, sizeof o->release);
}

void best_raw_text(const Stream *s, char *out, size_t cap) {
  if (!cap)
    return;
  char src[1200];
  snprintf(src, sizeof src, "%s\n%s\n%s", s->name, s->title, s->filename);
  size_t k = 0;
  int pend = 0;
  for (const unsigned char *p = (const unsigned char *)src; *p; p++) {
    if (p[0] == 0xe2 && p[1] == 0x80 && p[2] >= 0x8b && p[2] <= 0x8f) {
      p += 2;
      continue;
    }
    if (p[0] == 0xef && p[1] == 0xb8 && p[2] >= 0x80 && p[2] <= 0x8f) {
      p += 2;
      continue;
    }
    if (*p == '\n' || *p == ' ') {
      pend = pend || *p == '\n' ? 2 : 1;
      continue;
    }
    const char *sep = pend == 2 ? "  \xc2\xb7  " : " ";
    size_t sl = pend && k ? strlen(sep) : 0; /* the separator, the byte and the terminator all have to fit */
    if (k + sl + 2 > cap)
      break;
    memcpy(out + k, sep, sl);
    k += sl;
    pend = 0;
    out[k++] = (char)*p;
  }
  out[k] = 0;
}

#ifdef SB_BEST_PURE
int best_dts_mode(void) {
  return 0;
} /* the scoring test: Auto, as the web app scores */
int sb_pure_truehd_off; /* (the scoring test sets it: TrueHD sound Off) */
int best_truehd_mode(void) {
  return sb_pure_truehd_off;
}
#endif
#ifndef SB_BEST_PURE
/* the preferences from the store into o (best_order_for cleared them) */
static void best_prefs_read(BestOrder *o) {
  const char *pr = store_get("prefRes", "auto");
  o->res = !strcmp(pr, "2160") ? 2160 : !strcmp(pr, "1080") ? 1080 : !strcmp(pr, "720") ? 720 : 0;
  const char *pt = store_get("prefStreamType", "both");
  o->stype = best_stype_parse(pt);
  unsigned m = 0;
  for (const char *p = store_get("prefQuality", ""); *p;) {
    while (*p == ',' || *p == ' ')
      p++;
    const char *e = p;
    while (*e && *e != ',')
      e++;
    size_t len = (size_t)(e - p);
    while (len && p[len - 1] == ' ')
      len--;
    if (len == 5 && !strncasecmp(p, "remux", 5))
      m |= BEST_Q_REMUX;
    else if (len == 6 && !strncasecmp(p, "bluray", 6))
      m |= BEST_Q_BLURAY;
    else if (len == 3 && !strncasecmp(p, "web", 3))
      m |= BEST_Q_WEB;
    else if (len == 4 && !strncasecmp(p, "hdtv", 4))
      m |= BEST_Q_HDTV;
    p = *e ? e + 1 : e;
  }
  o->qmask = m == 15u ? 0 : m; /* none (or all) ticked: no effect */
}
void best_order_load(BestOrder *o) {
  best_order_for(store_get("autoBestRank", "picture"), store_get("autoBestOrder", ""), o);
  best_prefs_read(o);
}
int best_switch_on(void) {
  const char *v = store_get("autoBest", "");
  return *v ? !strcmp(v, "true") : SB_BEST_ON_BY_DEFAULT;
}
#if SB_BEST_ON_BY_DEFAULT
/* Android, Windows and macOS (no first-start guide there to switch it on): on until switched off. The first time, the
   line is measured quietly in the background (as switching it on in Settings does); until then the choice assumes a
   fast line */
static void on_default_speed(int ok, double mbps, void *ud) {
  (void)mbps;
  (void)ud;
  if (ok && !*store_get("autoBest", ""))
    store_set("autoBest", "true");
}
int best_on(void) {
  if (!*store_get("autoBest", "")) {
    static int asked;
    if (!asked && !best_speed_busy()) {
      asked = 1;
      best_caps_probe(NULL, NULL);
      best_speed_run(on_default_speed, NULL);
    }
  }
  return best_switch_on();
}
#else
int best_on(void) {
  return best_switch_on();
}
#endif
int best_first_on(void) {
  return !strcmp(store_get("autoBestMode", "best"), "first");
}
int best_wait_all(void) {
  return !strcmp(store_get("autoBestWait", "false"), "true");
}
int best_runtime(const cJSON *meta) {
  const cJSON *rt = meta ? cJSON_GetObjectItemCaseSensitive(meta, "runtime") : NULL;
  char b[64] = "";
  if (cJSON_IsString(rt) && rt->valuestring)
    snprintf(b, sizeof b, "%s", rt->valuestring);
  else if (cJSON_IsNumber(rt))
    snprintf(b, sizeof b, "%g", rt->valuedouble);
  return sb_runtime_min(b);
}
int best_dur(const cJSON *meta, const char *type) {
  int d = best_runtime(meta);
  return d ? d : (type && !strcmp(type, "series") ? 45 : 110);
}

/* ---- worker results, handed to the main thread ------------------------------------------------------ */
static pthread_mutex_t mailMu = PTHREAD_MUTEX_INITIALIZER;
static struct {
  int capsReady, capsSure, dtsCfg, speedReady, speedOk;
  TvCaps caps;
  double mbps;
} mail;

/* ---- what the TV can show and decode ---------------------------------------------------------------- */
static TvCaps caps;
static int capsKnown = -1, capsAsking, capsTrusted; /* trusted: kept or handed over, not a guess for this run */
static int capsDtsBase; /* DTS as the TV's config says (or Android's decoders): what playback learned goes over it */
typedef struct {
  void (*cb)(const TvCaps *, void *);
  void *ud;
} CapsWait;
static CapsWait capsWaits[8];
static int nCapsWaits;
const TvCaps *best_caps(void) {
#if SB_CAPS_FROM_ENV
  /* Android: the display's and decoders' answer is ready at start (MainActivity hands it over as SB_TVCAPS), so the
     caps are known before any choice or resume, as the kept caps are on a TV */
  if (capsKnown <= 0 && getenv("SB_TVCAPS")) {
    const char *ov = getenv("SB_TVCAPS"), *p;
    int x;
    TvCaps c = { 1080, 0, 0, 0, 0, 0 };
    if ((p = strstr(ov, "maxRes=")) && sscanf(p + 7, "%d", &x) == 1)
      c.maxRes = x;
    if ((p = strstr(ov, "hdr=")) && sscanf(p + 4, "%d", &x) == 1)
      c.hdr = x;
    if ((p = strstr(ov, "dv=")) && sscanf(p + 3, "%d", &x) == 1)
      c.dv = x;
    if ((p = strstr(ov, "av1=")) && sscanf(p + 4, "%d", &x) == 1)
      c.av1 = x;
    if ((p = strstr(ov, "dts=")) && sscanf(p + 4, "%d", &x) == 1)
      c.dts = x;
    if ((p = strstr(ov, "truehd=")) && sscanf(p + 7, "%d", &x) == 1)
      c.truehd = x;
    if ((p = strstr(ov, ",ac3=")) && sscanf(p + 5, "%d", &x) == 1)
      c.noac3 = !x;
    if ((p = strstr(ov, "eac3=")) && sscanf(p + 5, "%d", &x) == 1)
      c.noeac3 = !x;
    capsDtsBase = c.dts;
    caps = c;
    capsKnown = 1;
    capsTrusted = 1;
    fprintf(stderr, "[best] device: %dp, HDR %d, Dolby Vision %d, AV1 %d, DTS %d, TrueHD %d, AC3 %d, EAC3 %d\n",
            c.maxRes, c.hdr, c.dv, c.av1, c.dts, c.truehd, !c.noac3, !c.noeac3);
  }
#endif
  if (capsKnown < 0) {
    const cJSON *n = store_node("tvCaps2");
    capsKnown = 0;
    if (cJSON_IsObject(n) && cJSON_GetObjectItemCaseSensitive(n, "maxRes")) {
      caps.maxRes = (int)js_num(n, "maxRes", 1080);
      caps.hdr = js_bool(n, "hdr", 0);
      caps.dv = js_bool(n, "dv", 0);
      caps.av1 = js_bool(n, "av1", 0);
      caps.truehd = js_bool(n, "truehd", 0);
      capsKnown = 1;
      capsTrusted = 1;
      capsDtsBase = js_bool(n, "dtsCfg", 0);
    }
  } /* the old "dts" (a guess from the webOS release) no longer counts */ /* the old "dts" (a guess from the webOS
                                                                             release) no longer counts */
  if (capsKnown > 0) { /* what playback learned, each time: a "no" that expires gives the TV's own answer back */
    int l = best_learned("dts");
    caps.dts = l >= 0 ? l : capsDtsBase;
  }
  return capsKnown > 0 ? &caps : NULL;
}
/* the learned flags sit beside the asked ones in tvCaps2 ("dtsLearned", "hlsHevcOk", "dv81Hls", "dv5Hls", "dv7Native"):
 * kept when the caps are asked again */
static const char *learned_key(const char *what) {
  return !strcmp(what, "dts") ? "dtsLearned" : what;
}
/* Settings > Audio > DTS sound: "auto" (playback finds out), "convert" (always converted), "off" (the TV plays it) */
int best_dts_mode(void) {
  const char *m = store_get("dtsMode", "auto");
  return !strcmp(m, "convert") ? 1 : !strcmp(m, "off") ? 2 : 0;
}
/* Settings > Audio > TrueHD sound: "convert" (always converted, as before), "off" (the TV plays it: for one that
   decodes TrueHD or passes it to a receiver) */
int best_truehd_mode(void) {
  return !strcmp(store_get("truehdMode", "convert"), "off");
}
/* Settings > Playback > Dolby Vision: "auto" (its streams first, Blu-ray copies converted to it), "hdr10" (HDR10
   streams first, nothing converted to Dolby Vision) */
int best_dv_prefer(void) {
  return !strcmp(store_get("dvPrefer", "auto"), "hdr10");
}
/* a "no" counts for 14 days from when it was learned (its "<key>At", seconds), then the TV is tried again (a firmware
   update, or one bad stream taken for the TV's fault); one with no date (from 3.0.14 and before) no longer counts. A
   "yes" is kept */
#define LEARNED_NO_DAYS 14
static void at_key(const char *what, char *out, size_t cap) {
  snprintf(out, cap, "%sAt", learned_key(what));
}
int best_learned(const char *what) {
  const cJSON *n = store_node("tvCaps2"), *v = cJSON_GetObjectItemCaseSensitive(n, learned_key(what));
  if (!cJSON_IsBool(v))
    return -1;
  if (cJSON_IsTrue(v)) /* (a DTS "yes" is no longer learned: one kept from 3.0.14 and before came from 3 s of a track
                          the TV wasn't shown to play, and no longer counts) */
    return strcmp(learned_key(what), "dtsLearned") ? 1 : -1;
  char k[48];
  at_key(what, k, sizeof k);
  const cJSON *at = cJSON_GetObjectItemCaseSensitive(n, k);
  double age = cJSON_IsNumber(at) ? (double)time(NULL) - at->valuedouble : -1e18;
  return age > -86400 && age < LEARNED_NO_DAYS * 86400.0 ? 0 : -1; /* (a clock set back a day or more: tried again) */
}
void best_learn(const char *what, int yes) {
  if (best_learned(what) == !!yes)
    return;
  const cJSON *o = store_node("tvCaps2");
  cJSON *n = cJSON_IsObject(o) ? cJSON_Duplicate(o, 1) : cJSON_CreateObject();
  if (!n)
    return;
  char k[48];
  at_key(what, k, sizeof k);
  cJSON_DeleteItemFromObjectCaseSensitive(n, learned_key(what));
  cJSON_DeleteItemFromObjectCaseSensitive(n, k);
  cJSON_AddBoolToObject(n, learned_key(what), yes != 0);
  if (!yes)
    cJSON_AddNumberToObject(n, k, (double)time(NULL));
  store_set_node("tvCaps2", n);
  if (!strcmp(what, "dts") && capsKnown > 0)
    caps.dts = yes != 0;
  fprintf(stderr, "[best] learned: %s %s\n", what, yes ? "yes" : "no");
}
/* what playback learned is found out again at the next film */
void best_forget(const char *what) {
  const cJSON *o = store_node("tvCaps2");
  if (!cJSON_GetObjectItemCaseSensitive(o, learned_key(what)))
    return;
  cJSON *n = cJSON_Duplicate(o, 1);
  if (!n)
    return;
  char k[48];
  at_key(what, k, sizeof k);
  cJSON_DeleteItemFromObjectCaseSensitive(n, learned_key(what));
  cJSON_DeleteItemFromObjectCaseSensitive(n, k);
  store_set_node("tvCaps2", n);
}
/* a luna answer read the web's way: anything set and not false counts */
static int truthy(const cJSON *v) {
  return cJSON_IsTrue(v) || (cJSON_IsNumber(v) && v->valuedouble != 0) ||
         (cJSON_IsString(v) && v->valuestring && *v->valuestring) || cJSON_IsObject(v) || cJSON_IsArray(v);
}
static int webos_major(void) {
  const char *d = plat_device_name(), *p = d ? strstr(d, "webOS ") : NULL;
  return p ? atoi(p + 6) : 0;
}
static void *caps_worker(void *arg) {
  (void)arg;
  TvCaps c = FALLBACK;
  char *r = plat_luna_call("luna://com.webos.service.tv.systemproperty/getSystemInfo", "{\"keys\":[\"UHD\"]}", 3000);
  cJSON *j = r ? cJSON_Parse(r) : NULL;
  free(r);
  const cJSON *u = cJSON_GetObjectItemCaseSensitive(j, "UHD");
  if (cJSON_IsTrue(u) || (cJSON_IsString(u) && !strcmp(u->valuestring, "true")))
    c.maxRes = 2160;
  int sure = u != NULL;
  cJSON_Delete(j);
  if (!sure) {
    int lines = plat_panel_lines();
    if (lines >= 2160)
      c.maxRes = 2160; /* the service refused or kept quiet: the panel as SDL sees it */
    fprintf(stderr, "[best] no answer on the panel from the TV: %d lines from SDL; asked again next start\n", lines);
  }
  r = plat_luna_call("luna://com.webos.service.config/getConfigs",
                     "{\"configNames\":[\"tv.model.supportHDR\",\"tv.model.supportDolbyVisionHDR\"]}", 3000);
  j = r ? cJSON_Parse(r) : NULL;
  free(r);
  const cJSON *k = cJSON_GetObjectItemCaseSensitive(j, "configs");
  c.hdr = truthy(cJSON_GetObjectItemCaseSensitive(k, "tv.model.supportHDR"));
  c.dv = truthy(cJSON_GetObjectItemCaseSensitive(k, "tv.model.supportDolbyVisionHDR"));
  cJSON_Delete(j);
  /* The codecs: the TV's media engine has no query for them (the web asked its browser's canPlayType):
     - DTS: LG decoded it up to the 2019 sets, dropped it in 2020-2022, brought it back on some 2023/24 models only
       and dropped it again in 2025, so the release says nothing. A config key naming DTS is taken where the
       firmware has one (dtsCfg); what playback shows (best_learn) wins over it, and the player tries the TV's own
       decoder while nothing is known.
     - AV1: decoded from the 2020 sets on (webOS 5+), the 4K panels at least; earlier sets have no AV1 at all.
     - TrueHD: these TVs only pass it through to an eARC receiver and are silent without one: never counted.
     A wrong "no" only costs a little score; a wrong "yes" would pick a stream that plays without sound or
     picture, so every doubt is a no. */
  int v = webos_major(), dtsCfg = -1;
  c.dts = 0;
  c.av1 = v >= 6 || (v == 5 && c.maxRes == 2160);
  c.truehd = 0;
  r = plat_luna_call("luna://com.webos.service.config/getConfigs", "{\"configNames\":[\"tv.model.*\"]}", 3000);
  j = r ? cJSON_Parse(r) : NULL;
  free(r);
  k = cJSON_GetObjectItemCaseSensitive(j, "configs");
  if (cJSON_IsObject(k)) {
    const cJSON *e;
    cJSON_ArrayForEach(e, k) {
      if (!e->string || !cJSON_IsBool(e))
        continue; /* tv.model.supportDTS and the like, on firmware that has one */
      char lk[96];
      size_t q = 0;
      for (; e->string[q] && q + 1 < sizeof lk; q++)
        lk[q] = (char)(e->string[q] >= 'A' && e->string[q] <= 'Z' ? e->string[q] + 32 : e->string[q]);
      lk[q] = 0;
      if (strstr(lk, "dts") && !strstr(lk, "pass") && !strstr(lk, "spdif")) {
        dtsCfg = cJSON_IsTrue(e);
        fprintf(stderr, "[best] the TV's config: %s %s\n", e->string, dtsCfg ? "true" : "false");
      }
    }
  }
  cJSON_Delete(j);
  c.dts = dtsCfg == 1; /* what playback learned is applied on the main thread (caps_landed) */
  const char *ov = getenv("SB_TVCAPS"); /* testing: SB_TVCAPS="maxRes=2160,hdr=1,dv=1,av1=0,dts=1,truehd=0" */
  if (ov) {
    int x;
    const char *p;
    if ((p = strstr(ov, "maxRes=")) && sscanf(p + 7, "%d", &x) == 1)
      c.maxRes = x;
    if ((p = strstr(ov, "hdr=")) && sscanf(p + 4, "%d", &x) == 1)
      c.hdr = x;
    if ((p = strstr(ov, "dv=")) && sscanf(p + 3, "%d", &x) == 1)
      c.dv = x;
    if ((p = strstr(ov, "av1=")) && sscanf(p + 4, "%d", &x) == 1)
      c.av1 = x;
    if ((p = strstr(ov, "dts=")) && sscanf(p + 4, "%d", &x) == 1)
      c.dts = x;
    if ((p = strstr(ov, "truehd=")) && sscanf(p + 7, "%d", &x) == 1)
      c.truehd = x;
  }
  fprintf(stderr, "[best] TV: %dp, HDR %d, Dolby Vision %d, AV1 %d, DTS %d, TrueHD %d (webOS %d)\n", c.maxRes, c.hdr,
          c.dv, c.av1, c.dts, c.truehd, v);
  pthread_mutex_lock(&mailMu);
  mail.caps = c;
  mail.capsSure = sure;
  mail.dtsCfg = dtsCfg;
  mail.capsReady = 1;
  pthread_mutex_unlock(&mailMu);
  return NULL;
}
void best_caps_probe(void (*cb)(const TvCaps *c, void *ud), void *ud) {
  if (best_caps()) {
    if (cb)
      cb(&caps, ud);
    return;
  }
  if (cb && nCapsWaits < 8) {
    capsWaits[nCapsWaits].cb = cb;
    capsWaits[nCapsWaits].ud = ud;
    nCapsWaits++;
  }
  if (capsAsking)
    return;
  capsAsking = 1;
  pthread_t t;
  if (pthread_create(&t, NULL, caps_worker, NULL)) {
    capsAsking = 0;
    caps_worker(NULL);
    return;
  }
  pthread_detach(t);
}
static void caps_landed(const TvCaps *c, int sure, int dtsCfg) {
  caps = *c;
  capsKnown = 1;
  capsTrusted = sure;
  capsAsking = 0;
  capsDtsBase = c->dts; /* (what playback learned goes over it in best_caps) */
  if (sure) { /* kept only when the TV answered: a guess serves this run only */
    cJSON *n = cJSON_CreateObject();
    cJSON_AddNumberToObject(n, "maxRes", c->maxRes);
    cJSON_AddBoolToObject(n, "hdr", c->hdr);
    cJSON_AddBoolToObject(n, "dv", c->dv);
    cJSON_AddBoolToObject(n, "av1", c->av1);
    cJSON_AddBoolToObject(n, "truehd", c->truehd);
    if (dtsCfg >= 0)
      cJSON_AddBoolToObject(n, "dtsCfg", dtsCfg);
    /* what playback taught stays */
    static const char *const KEEP[] = { "dtsLearned", "hlsHevcOk", "dv81Hls", "dv5Hls", "dv7Native" };
    for (size_t i = 0; i < sizeof KEEP / sizeof KEEP[0]; i++) {
      int v = best_learned(KEEP[i]); /* (an expired "no" is dropped) */
      if (v >= 0)
        cJSON_AddBoolToObject(n, KEEP[i], v);
      if (v == 0) { /* with the day it was learned */
        char k[48];
        at_key(KEEP[i], k, sizeof k);
        const cJSON *at = cJSON_GetObjectItemCaseSensitive(store_node("tvCaps2"), k);
        if (cJSON_IsNumber(at))
          cJSON_AddNumberToObject(n, k, at->valuedouble);
      }
    }
    store_set_node("tvCaps2", n);
  }
  best_caps(); /* what playback learned over the TV's answer, for the waiting ones too */
  int nw = nCapsWaits;
  CapsWait w[8];
  memcpy(w, capsWaits, sizeof w);
  nCapsWaits = 0;
  for (int i = 0; i < nw; i++)
    w[i].cb(&caps, w[i].ud);
}

/* ---- the line: three downloads for 7 s, the first second left out (connections still opening) ---------- */
#define SPEED_URL "https://speed.cloudflare.com/__down?bytes=50000000"
#define WARM_MS 1000
#define END_MS 7000
static struct {
  volatile int stop;
  Uint32 t0;
  long long bytes;
  pthread_mutex_t mu;
} SP = { 0, 0, 0, PTHREAD_MUTEX_INITIALIZER };
static int speedBusy;
static double speedAt;
static void (*speedCb)(int, double, void *);
static void *speedUd;
static volatile int speedDropped;
static int speed_sink(const unsigned char *p, size_t n, void *ud) {
  (void)p;
  (void)ud;
  Uint32 el = SDL_GetTicks() - SP.t0;
  if (SP.stop || el >= END_MS)
    return 0;
  if (n && el >= WARM_MS) {
    pthread_mutex_lock(&SP.mu);
    SP.bytes += (long long)n;
    pthread_mutex_unlock(&SP.mu);
  }
  return 1;
}
static void *speed_one(void *arg) {
  (void)arg;
  for (;;) {
    Uint32 el = SDL_GetTicks() - SP.t0;
    if (SP.stop || el >= END_MS)
      break;
    int st = net_stream_sync(SPEED_URL, (int)(END_MS - el) + 300, speed_sink, NULL);
    el = SDL_GetTicks() - SP.t0;
    if (st <= 0 || SP.stop || el >= END_MS - 500)
      break;
  } /* a download that finished early: another one */
  return NULL;
}
static void *speed_boss(void *arg) {
  (void)arg;
  pthread_t w[3];
  int nw = 0;
  for (int i = 0; i < 3; i++)
    if (!pthread_create(&w[nw], NULL, speed_one, NULL))
      nw++;
  while (!SP.stop && SDL_GetTicks() - SP.t0 < END_MS)
    SDL_Delay(20);
  Uint32 now = SDL_GetTicks();
  SP.stop = 1;
  for (int i = 0; i < nw; i++)
    pthread_join(w[i], NULL);
  double secs = fmax(0.5, ((double)((now - SP.t0) < END_MS ? (now - SP.t0) : END_MS) - WARM_MS) / 1000),
         mbps = floor(SP.bytes * 8 / secs / 1e5 + 0.5) / 10;
  fprintf(stderr, "[best] speed: %.1f Mbps (%lld bytes in %.1f s)%s\n", mbps, SP.bytes, secs,
          speedDropped ? ", cancelled" : "");
  pthread_mutex_lock(&mailMu);
  mail.speedOk = SP.bytes > 0 && mbps > 0;
  mail.mbps = mbps;
  mail.speedReady = 1;
  pthread_mutex_unlock(&mailMu);
  return NULL;
}
double best_speed_live(void) { /* the speed so far, once the first second has passed */
  if (!speedBusy)
    return 0;
  Uint32 el = SDL_GetTicks() - SP.t0;
  if (el < WARM_MS + 400)
    return 0;
  if (el > END_MS)
    el = END_MS;
  pthread_mutex_lock(&SP.mu);
  long long by = SP.bytes;
  pthread_mutex_unlock(&SP.mu);
  return by * 8.0 / ((el - WARM_MS) / 1000.0) / 1e6;
}
double best_net_mbps(void) {
  return atof(store_get("netMbps", "0"));
}
int best_speed_busy(void) {
  return speedBusy;
}
double best_speed_since(void) {
  return speedBusy ? app_now() - speedAt : -1;
}
void best_speed_run(void (*cb)(int, double, void *), void *ud) {
  if (speedBusy)
    return;
  speedBusy = 1;
  speedAt = app_now();
  speedCb = cb;
  speedUd = ud;
  speedDropped = 0;
  SP.stop = 0;
  SP.bytes = 0;
  SP.t0 = SDL_GetTicks();
  pthread_t t;
  if (pthread_create(&t, NULL, speed_boss, NULL)) {
    speedBusy = 0;
    if (cb)
      cb(0, 0, ud);
    return;
  }
  pthread_detach(t);
}
void best_speed_cancel(void) {
  if (!speedBusy)
    return;
  speedDropped = 1;
  SP.stop = 1;
}
static void speed_landed(int ok, double mbps) {
  speedBusy = 0;
  if (speedDropped)
    return;
  if (ok) {
    char b[32];
    snprintf(b, sizeof b, "%.1f", mbps);
    size_t n = strlen(b);
    if (n > 2 && !strcmp(b + n - 2, ".0"))
      b[n - 2] = 0;
    store_set("netMbps", b);
    snprintf(b, sizeof b, "%.0f", (double)time(NULL) * 1000);
    store_set("netAt", b);
  }
  if (speedCb)
    speedCb(ok, mbps, speedUd);
}

/* ---- choosing for Play ------------------------------------------------------------------------------- */
/* The player's title art comes up at once and stays while the addons answer. All answered: chosen at once; some
   still answering: up to 12 s for them (most answer in 1-3 s, debrid aggregators give their own sources in
   7-15 s), then the best of what came, or, with nothing usable yet, up to 30 s. One quiet line says what it
   waits for.
   Settings > Playback > Automatic pick > "First in the addon's list" (autoBestMode "first") ranks nothing: the pick is
   the first playable stream of the first addon, in the account's addon order (the order of the streams list), that
   has one, and within that addon the order it returned (the addon's own sorting and filtering stand, the language
   ordering of the list is not applied). Playable means only that the stream can work at all: it has an address
   (not an "open on another device" link), it is not an addon's rate-limit notice, it is not P2P on a build without
   the engine and it did not just fail. Cams,
   uncached files, thin swarms, a picture above the panel and a line too slow are NOT reasons to pass a stream
   over: the addon put it there. Here the pick is made as soon as every addon before the first one with a playable
   stream has answered; the addons after it are not waited for. An earlier addon that is still out holds the
   pick back until it answers or the 12 s run out, then the first playable stream of what came wins.
   Ranked mode only, Settings > Autoplay > "Wait for all addons" off: sooner than that, but only for a pick that could
   hardly be bettered (best_pick_is_ideal: the panel's own resolution, direct, carried by the measured line, sound and
   wanted language fine) once BEST_EARLY_GRACE seconds have passed since a stream first became usable, so the other
   quick addons are still heard. A pick short of that, or any doubt (caps only guessed, line never measured, runtime not
   known), waits exactly as above: the 12 s and 30 s limits do not move. With the setting on (default off) there is no
   early pick: the choice is made when every addon has answered or failed, or at the limits above, from all of
   them, so an addon that is quick never decides for the ones that are slower. */
#define BEST_EARLY_GRACE 1.5 /* s from the first usable answer to the earliest early pick */
/* streams that failed: by their address, and by their file as the addon describes it (behaviorHints.filename and
   videoSize), since some addons (AIOStreams on ElfHosted, #494) seal every answer's links anew, so the file that just
   failed comes back from the next request under an address never seen. Only for a while: a connection or a server that
   was down fails every stream it is asked for, and a TV keeps the app running for days */
#define SKIPPED_MAX 48
#define SKIPPED_SEC 1800
static unsigned long long skipped[SKIPPED_MAX];
static double skippedAt[SKIPPED_MAX];
static int nSkipped;
static unsigned long long url_hash(const char *u) {
  unsigned long long h = 1469598103934665603ull;
  for (; *u; u++) {
    h ^= (unsigned char)*u;
    h *= 1099511628211ull;
  }
  return h;
}
static unsigned long long file_key(const Stream *s) { /* 0: the addon does not say which file it is */
  if (!s->filename[0] || !(s->size > 0))
    return 0;
  char k[300];
  snprintf(k, sizeof k, "%s|%.0f", s->filename, s->size);
  return url_hash(k) ^ 0x9e3779b97f4a7c15ull;
}
static void skip_add(unsigned long long h) {
  skippedAt[nSkipped % SKIPPED_MAX] = app_now();
  skipped[nSkipped++ % SKIPPED_MAX] = h;
}
void best_skip(const Stream *s) {
  if (!s || !s->url[0])
    return;
  skip_add(url_hash(s->url));
  unsigned long long f = file_key(s);
  if (f)
    skip_add(f);
}
static int was_skipped(const Stream *s) {
  unsigned long long h = url_hash(s->url), f = file_key(s);
  for (int i = 0; i < nSkipped && i < SKIPPED_MAX; i++)
    if ((skipped[i] == h || (f && skipped[i] == f)) && app_now() - skippedAt[i] < SKIPPED_SEC)
      return 1;
  return 0;
}
int best_skipped(const Stream *s) {
  return was_skipped(s);
}
static struct {
  unsigned tok;
  int on, done, fin, wait, said3, t12, t30, dur, durKnown, first, hasUse, tGrace, waitAll;
  double t0, useAt; /* useAt: when a stream was first usable (hasUse) */
  char type[16], vid[80];
  BestLangs langs; /* the languages of this choice, fixed when it starts */
  BestOrder ord; /* the ranking order of this choice, fixed when it starts (the setting may change meanwhile) */
  int hasLang; /* a rated stream names the wanted language (tier 0, or 1 with a second language) */
  int noLangList; /* autoBestNoLang "list": no stream in the wanted language is not played, the list is shown */
  int *place, placeCap; /* each stream of all: its addon's place in the viewer's addon order */
  int at[ADDONS_MAX], nAt; /* that place of each addon asked, by the index its answer comes with */
  Stream *all;
  BestFirst fs; /* "first" mode: the one candidate kept and the addons that have answered */
  int n, cap;
  int graceScanned, ranked, winner, skipRevision;
  TvCaps rankCaps;
  double rankMbps;
  BestRate rank;
  int (*prefer)(const Stream *s);
  int preferred;
  Stream preferredStream;
  BestStatusCb status;
  BestDoneCb cb;
  void *ud;
} F;
static void flow_end(void) {
  F.on = 0;
  free(F.all);
  free(F.place);
  F.all = NULL;
  F.place = NULL;
  F.n = F.cap = F.placeCap = 0;
}
static void say(void) {
  if (!F.on || F.fin || !F.status)
    return;
  int slow = F.wait > 0 && app_now() - F.t0 > 2.8;
  char t[256], n[16]; /* only when it takes a while: some addons are slow */
  size_t k = snprintf(t, sizeof t, "%s",
                      F.prefer ? T("Finding the closest source\xe2\x80\xa6") : T("Choosing the best stream"));
  if (F.n) {
    snprintf(n, sizeof n, "%d", F.n);
    k += snprintf(t + k, sizeof t - k, "  \xc2\xb7  %s", T1("{n} found", "n", n));
  }
  if (slow && k < sizeof t) {
    snprintf(n, sizeof n, "%d", F.wait);
    snprintf(t + k, sizeof t - k, "  \xc2\xb7  %s",
             F.wait == 1 ? T("waiting for 1 addon") : T1("waiting for {n} addons", "n", n));
  }
  F.status(t, F.ud);
}
/* "First in the addon's list": a stream that cannot work at all is not a candidate: an addon's rate-limit notice, a P2P
   stream on a build without the P2P engine, one that just failed (the stream's address is also checked by
   best_first_offer); ranked mode checks the same */
_Static_assert(ADDONS_MAX <= BEST_FIRST_ADDONS, "BestFirst must have a place for every addon");
/* Next source: the streams the viewer passed over for one video. Left out of that video's choices only and never taken
   for failed (a stream that plays may have been passed for its quality); best_pass_clear() forgets them. By address
   and by the file the addon names (filename and size): some addons seal every answer's links anew */
#define PASSED_MAX 256
static unsigned long long passed[PASSED_MAX];
static int nPassed;
static char passedVid[80];
static unsigned long long passed_file(const Stream *s) {
  if (!s->filename[0] || !(s->size > 0))
    return 0;
  char k[300];
  snprintf(k, sizeof k, "%s|%.0f", s->filename, s->size);
  return url_hash(k) ^ 0x9e3779b97f4a7c15ull;
}
void best_pass(const char *vid, const Stream *s) {
  if (!vid || !s || !s->url[0])
    return;
  if (strcmp(vid, passedVid)) {
    nPassed = 0;
    snprintf(passedVid, sizeof passedVid, "%s", vid);
  }
  passed[nPassed++ % PASSED_MAX] = url_hash(s->url);
  unsigned long long f = passed_file(s);
  if (f)
    passed[nPassed++ % PASSED_MAX] = f;
}
void best_pass_clear(void) {
  nPassed = 0;
  passedVid[0] = 0;
}
static int was_passed(const Stream *s) {
  if (!nPassed || strcmp(F.vid, passedVid))
    return 0;
  unsigned long long h = url_hash(s->url), f = passed_file(s);
  for (int i = 0; i < nPassed && i < PASSED_MAX; i++)
    if (passed[i] == h || (f && passed[i] == f))
      return 1;
  return 0;
}
static int first_usable_and_fresh(const Stream *s) {
  if (sb_stream_is_limit(s) || was_skipped(s) || was_passed(s))
    return 0;
  if (stype_no_p2p(&F.ord) && is_p2p(s))
    return 0; /* Stream type "never P2P": a P2P stream is never played automatically (the list still has it) */
  return !(s->p2p || !strncmp(s->url, "p2p://", 6)) || p2p_available();
}
/* An early pick (best_pick_is_ideal: the panel's resolution, the wanted language, a direct stream) can hardly be
   bettered only for the presets: the web app's score and the language preset. A custom order (the addon criterion
   included) always waits for every addon or the timeout */
static int order_allows_early(const BestOrder *o) {
  if (o->picture || !o->n)
    return 1;
  BestOrder lang;
  best_order_parse("lang,res,quality,size,direct,addon", &lang);
  return o->n == lang.n && !memcmp(o->c, lang.c, sizeof(int) * (size_t)lang.n);
}
/* A likely release match can be a different dub. Keep it unless a playable
   alternative names the wanted language better. Exact torrent matches skip this check. */
static int likely_kept(void) {
  if (!F.langs.pri[0])
    return 1;
  const TvCaps *c = best_caps();
  if (!c)
    c = &FALLBACK;
  double mbps = best_net_mbps();
  const BestLangs *wasLangs = curLangs;
  const BestOrder *wasOrd = curOrd;
  curLangs = &F.langs;
  curOrd = &F.ord;
  BestRate mine, other;
  int keep = 1;
  if (rate(&F.preferredStream, c, mbps, F.dur, &mine, NULL) && mine.tier > 0)
    for (int i = 0; i < F.n && keep; i++) {
      const Stream *s = &F.all[i];
      if (s->url[0] && first_usable_and_fresh(s) && rate(s, c, mbps, F.dur, &other, NULL) &&
          other.tier >= 0 && other.tier < mine.tier)
        keep = 0;
    }
  curLangs = wasLangs;
  curOrd = wasOrd;
  return keep;
}
static void decide(int force) {
  if (!F.on || F.fin)
    return;
  double now = app_now(), el = now - F.t0;
  BestRate r;
  const Stream *b;
  if (F.prefer && !F.done && !force && el < 12 && F.preferred < 2)
    return; /* another addon may still have the same pack */
  int usePreferred = F.preferred && first_usable_and_fresh(&F.preferredStream);
  if (usePreferred && F.preferred < 2 && !F.first) {
    usePreferred = likely_kept();
    if (!usePreferred)
      fprintf(stderr, "[best] next episode: the same release names the wanted language worse: the normal pick\n");
  }
  if (usePreferred) {
    memset(&r, 0, sizeof r);
    b = &F.preferredStream;
    snprintf(r.sum, sizeof r.sum, "%s", b->addon);
    fprintf(stderr, "[best] next episode: same %s\n", F.preferred == 2 ? "season pack" : "release");
  } else if (F.first) {
    int at = 0;
    b = best_first_ready(&F.fs, F.done || force || el >= 12, &at);
    if (b) {
      memset(&r, 0, sizeof r);
      if (!best_rate(b, NULL, -1, F.dur, &r)) { /* (left out by the scoring: said by its addon's name) */
        memset(&r, 0, sizeof r);
        snprintf(r.sum, sizeof r.sum, "%s", b->addon);
      }
      r.s = b;
      fprintf(stderr, "[best] first in the addon's list: %s, place %d of the addons\n", b->addon, at + 1);
    }
  } else {
    int early = !F.done && !force && el < 12;
    if (early && F.waitAll)
      return; /* every addon is heard (or the 12 s run out): a stream that arrives later can still rank above this one
               */
    double mbps = best_net_mbps();
    const TvCaps *c = best_caps();
    const BestOrder *savedOrd = curOrd;
    const BestLangs *saved = curLangs;
    curLangs = &F.langs;
    curOrd = &F.ord;
    if (early && !F.hasUse) {
      /* Start grace at the first usable reply, even if the speed measurement is still running. */
      for (; F.graceScanned < F.n; F.graceScanned++) {
        const Stream *s = &F.all[F.graceScanned];
        if (s->url[0] && first_usable_and_fresh(s) && rate(s, c ? c : &FALLBACK, mbps, F.dur, NULL, NULL)) {
          F.hasUse = 1;
          F.useAt = now;
          break;
        }
      }
    }
    if (early &&
        (!F.hasUse || now - F.useAt < BEST_EARLY_GRACE || !capsTrusted || !c || !isfinite(mbps) || mbps <= 0)) {
      curLangs = saved;
      curOrd = savedOrd;
      return;
    }
    if (!c)
      c = &FALLBACK;
    if (F.ranked && (F.rankMbps != mbps || memcmp(&F.rankCaps, c, sizeof *c) || F.skipRevision != nSkipped))
      F.ranked = 0;
    if (!F.ranked) {
      F.rankCaps = *c;
      F.rankMbps = mbps;
      F.skipRevision = nSkipped;
      F.winner = -1;
      F.hasLang = 0;
    }
    /* Reallocation can move the streams. The index survives and supplies the current pointer. */
    F.rank.s = F.winner >= 0 ? &F.all[F.winner] : NULL;
    for (; F.ranked < F.n; F.ranked++) {
      const Stream *s = &F.all[F.ranked];
      BestRate candidate;
      if (s->url[0] && first_usable_and_fresh(s) && rate(s, c, mbps, F.dur, &candidate, NULL)) {
        candidate.place = F.ranked < F.placeCap ? F.place[F.ranked] : 0;
        if (candidate.tier == 0 || candidate.tier == 1)
          F.hasLang = 1;
        if (better_by(&candidate, &F.rank, &F.ord)) {
          F.rank = candidate;
          F.winner = F.ranked;
        }
      }
    }
    curLangs = saved;
    curOrd = savedOrd;
    r = F.rank;
    b = r.s;
    if (early) {
      if (!F.durKnown || !ideal_ord(&r, c, mbps, &F.langs, &F.ord) || !order_allows_early(&F.ord))
        return;
      fprintf(stderr, "[best] early pick after %.1f s, %d streams so far\n", el, F.n);
    }
  }
  if (!b) {
    if (!F.done && el < 30)
      return;
    F.fin = 1;
    BestDoneCb cb = F.cb;
    void *ud = F.ud;
    fprintf(stderr, "[best] nothing suits this TV (%d streams)\n", F.n);
    flow_end();
    if (cb)
      cb(NULL, NULL, ud);
    return;
  }
  /* No stream names the wanted language and the user would rather choose (autoBestNoLang "list"): nothing is played.
     Only here, on the final choice (an early pick has tier 0, so it never gets this far), and only when NO rated
     stream names it (F.hasLang), not when the winner just is not in it */
  if (b != &F.preferredStream && !F.first && F.noLangList && F.langs.pri[0] && best_lang_known(F.langs.pri)) {
    if (!F.hasLang) {
      BestRate none;
      memset(&none, 0, sizeof none);
      const char *nm = subs_lang_name(F.langs.pri);
      snprintf(none.sum, sizeof none.sum, "%s",
               T1("No stream in {lang}. Pick one from the list", "lang", nm ? T(nm) : F.langs.pri));
      F.fin = 1;
      BestDoneCb cb = F.cb;
      void *ud = F.ud;
      fprintf(stderr, "[best] no stream in %s (%d streams): the list\n", F.langs.pri, F.n);
      flow_end();
      if (cb)
        cb(NULL, &none, ud);
      return;
    }
  }
  F.fin = 1;
  char info[2048];
  best_stream_info(b, info, sizeof info);
  if (strlen(info) > 160)
    info[160] = 0;
  fprintf(stderr, "[best] %s | %s\n", r.sum, info);
  Stream pick = *b;
  if (F.status)
    F.status(r.sum, F.ud);
  r.s = &pick;
  BestDoneCb cb = F.cb;
  void *ud = F.ud;
  flow_end();
  if (cb)
    cb(&pick, &r, ud);
}
/* The viewer's addon order among the addons asked for this video (0, 1, 2... with no gaps: "First in the addon's list"
   waits for every place before its candidate's), taken once: the setting and the addons may change while they answer */
static void places_take(void) {
  static StreamAddon a[ADDONS_MAX];
  unsigned long long prio[ADDONS_MAX];
  int n = sb_stream_addons(F.type, F.vid, a, ADDONS_MAX), np = sb_addon_prio_keys(prio, ADDONS_MAX), rank[ADDONS_MAX];
  for (int i = 0; i < n; i++)
    rank[i] = prio_at(prio, np, a[i].key);
  for (int i = 0; i < n; i++) {
    F.at[i] = 0;
    for (int j = 0; j < n; j++)
      F.at[i] += rank[j] < rank[i] || (rank[j] == rank[i] && j < i);
  }
  F.nAt = n;
}
static int place_of(int gi) {
  return gi >= 0 && gi < F.nAt ? F.at[gi] : gi;
}
static void on_part(StreamGroup *g, int gi, void *ud) {
  if (F.on && !F.fin && (unsigned)(uintptr_t)ud == F.tok) {
    g->n = best_hide_filter(g->items, g->n, NULL); /* a source in another audio language is never a candidate */
    if (F.prefer)
      for (int i = 0; i < g->n; i++) {
        const Stream *s = &g->items[i];
        if (!s->url[0] || !first_usable_and_fresh(s))
          continue;
        int match = F.prefer(s);
        if (match > F.preferred) {
          F.preferred = match;
          F.preferredStream = *s;
        }
      }
    if (F.first) {
      best_first_offer(&F.fs, g->items, g->n, place_of(gi), first_usable_and_fresh);
      if (g->n > 0 && g->n <= INT_MAX - F.n)
        F.n += g->n;
    } else if (g->n > 0 && g->n <= INT_MAX - F.n) {
      int need = F.n + g->n;
      if (need > F.cap) {
        /* the streams and their places grow together: both or neither (the capacities stay equal). By what is needed: a
           stream is 7 KB, the parts are few, and this is just when the player opens */
        int cap = need;
        Stream *all = (size_t)cap <= SIZE_MAX / sizeof *all ? realloc(F.all, (size_t)cap * sizeof *all) : NULL;
        if (all)
          F.all = all; /* (the old block is gone; its contents are kept, so the old capacity still holds) */
        int *pl = all ? realloc(F.place, (size_t)cap * sizeof *pl) : NULL;
        if (pl)
          F.place = pl;
        if (all && pl)
          F.cap = F.placeCap = cap;
      }
      if (need <= F.cap && need <= F.placeCap) {
        memcpy(F.all + F.n, g->items, (size_t)g->n * sizeof *g->items);
        for (int i = 0; i < g->n; i++)
          F.place[F.n + i] = place_of(gi); /* (ties between equal streams go to the earlier addon) */
        F.n = need;
      }
    }
    say();
    decide(0);
  }
  free(g->items); /* the part's streams belong to whoever receives them */
}
static void on_ans(int pending, int count, int idx, void *ud) {
  (void)count;
  if (!F.on || (unsigned)(uintptr_t)ud != F.tok)
    return;
  F.wait = pending;
  if (F.on && !F.fin)
    best_first_answered(&F.fs, place_of(idx)); /* an addon with nothing to show also counts as answered */
  say();
  if (F.first)
    decide(0); /* an earlier addon that answered empty may free the pick of a later one */
}
static void on_done(int total, void *ud) {
  (void)total;
  if ((unsigned)(uintptr_t)ud != F.tok || !F.on)
    return;
  F.done = 1;
  decide(1);
}
static void on_caps(const TvCaps *c, void *ud) {
  (void)c;
  if (!F.on || (unsigned)(uintptr_t)ud != F.tok)
    return;
  places_take();
  sb_streams_ex(F.type, F.vid, on_part, on_done, on_ans, ud);
}
unsigned best_choose(const char *type, const char *vid, int durMin, BestStatusCb status, BestDoneCb done, void *ud) {
  return best_choose_preferred(type, vid, durMin, status, done, ud, NULL);
}
unsigned best_choose_preferred(const char *type, const char *vid, int durMin, BestStatusCb status, BestDoneCb done,
                               void *ud, int (*prefer)(const Stream *s)) {
  return best_choose_ex(type, vid, durMin, status, done, ud, prefer, 0);
}
unsigned best_choose_ex(const char *type, const char *vid, int durMin, BestStatusCb status, BestDoneCb done, void *ud,
                        int (*prefer)(const Stream *s), int playAnyLanguage) {
  static unsigned tokN;
  flow_end();
  memset(&F, 0, sizeof F);
  audiolang_langs(type, vid, &F.langs); /* the user's audio and subtitle languages, for this choice (from the
                                           arguments: F was just cleared) */
  F.first = best_first_on();
  F.waitAll = best_wait_all();
  best_order_load(&F.ord);
  F.noLangList = !playAnyLanguage && !strcmp(store_get("autoBestNoLang", "play"), "list");
  F.tok = ++tokN;
  F.on = 1;
  F.wait = -1;
  F.t0 = app_now();
  F.durKnown = durMin > 0;
  F.dur = F.durKnown ? durMin : type && !strcmp(type, "series") ? 45 : 110;
  F.prefer = prefer;
  F.status = status;
  F.cb = done;
  F.ud = ud;
  snprintf(F.type, sizeof F.type, "%s", type);
  snprintf(F.vid, sizeof F.vid, "%s", vid);
  unsigned tok = F.tok;
  say();
  best_caps_probe(on_caps, (void *)(uintptr_t)tok);
  return tok;
}
void best_choose_cancel(unsigned tok) {
  if (F.on && F.tok == tok)
    flow_end();
}

void best_tick(void) {
  static unsigned frame;
  if (frame == app_frame() && frame)
    return;
  frame = app_frame(); /* safe to call from more than one place */
  int cr = 0, csure = 0, ccfg = -1, sr = 0, sok = 0;
  TvCaps c;
  double mb = 0;
  pthread_mutex_lock(&mailMu);
  if (mail.capsReady) {
    cr = 1;
    c = mail.caps;
    csure = mail.capsSure;
    ccfg = mail.dtsCfg;
    mail.capsReady = 0;
  }
  if (mail.speedReady) {
    sr = 1;
    sok = mail.speedOk;
    mb = mail.mbps;
    mail.speedReady = 0;
  }
  pthread_mutex_unlock(&mailMu);
  if (cr) {
    caps_landed(&c, csure, ccfg);
    if (F.on && F.tGrace)
      decide(0);
  }
  if (sr) {
    speed_landed(sok, mb);
    if (sok && F.on && F.tGrace)
      decide(0); /* the line was measured after the grace ended: an ideal pick already in goes now */
  }
  if (F.on) {
    double el = app_now() - F.t0;
    if (!F.said3 && el >= 3) {
      F.said3 = 1;
      say();
    }
    if (F.on && F.hasUse && !F.tGrace && app_now() - F.useAt >= BEST_EARLY_GRACE) {
      F.tGrace = 1; /* the grace is over: an ideal pick that came meanwhile goes now, not at the next answer */
      decide(0);
    }
    if (F.on && !F.t12 && el >= 12.1) {
      F.t12 = 1;
      decide(0);
    }
    if (F.on && !F.t30 && el >= 30.1) {
      F.t30 = 1;
      decide(1);
    }
  }
}
#endif

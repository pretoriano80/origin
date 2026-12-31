/* which of the TV's audio tracks is which of the file's (core/audmap.h), when both lists hold the same number */
#include "core/audmap.h"
#include <stdio.h>
#include <stdlib.h>

static int bad;

static int read_file(const char *s, MkvAudio *out) { /* "cs:DTS:6,cs:EAC3:6*": language, codec, channels, * default */
  int n = 0;
  for (; s; s = strchr(s, ',') ? strchr(s, ',') + 1 : NULL, n++) {
    char codec[16] = "", star = 0;
    MkvAudio *a = &out[n];
    memset(a, 0, sizeof *a);
    a->n = n;
    sscanf(s, "%15[^:]:%15[^:]:%d%c", a->lang, codec, &a->channels, &star);
    snprintf(a->codec, sizeof a->codec, "A_%s", codec);
    a->def = star == '*';
  }
  return n;
}
static int read_tv(const char *s, VidTrack *out) {
  int n = 0;
  for (; s; s = strchr(s, ',') ? strchr(s, ',') + 1 : NULL, n++) {
    memset(&out[n], 0, sizeof out[n]);
    out[n].idx = n;
    sscanf(s, "%15[^:]:%15[^:]:%d", out[n].lang, out[n].codec, &out[n].channels);
  }
  return n;
}
static void check(const char *what, const char *file, const char *tv, const char *want) {
  MkvAudio f[AUDMAP_MAX];
  VidTrack t[AUDMAP_MAX];
  int map[AUDMAP_MAX], n = read_file(file, f), m = read_tv(tv, t);
  char got[128] = "";
  if (n != m) {
    printf("  %s: %d tracks against %d\n", what, n, m);
    bad++;
    return;
  }
  audmap_same_count(f, t, n, map);
  for (int i = 0; i < n; i++)
    snprintf(got + strlen(got), sizeof got - strlen(got), "%s%d", i ? " " : "", map[i]);
  int ok = !strcmp(got, want);
  printf("  %-62s %s\n", what, ok ? "ok" : "WRONG");
  if (!ok) {
    printf("    got %s, expected %s\n", got, want);
    bad++;
  }
}
int main(void) {
  printf("the TV's names\n");
  static const struct {
    const char *codec;
    int kind;
  } K[] = { { "A_DTS", 1 }, { "dts", 1 },    { "A_TRUEHD", 2 }, { "true-hd", 2 }, { "TrueHD", 2 },
            { "mlp", 2 },   { "A_EAC3", 0 }, { "ac3", 0 },      { "", 0 } };
  for (size_t i = 0; i < sizeof K / sizeof *K; i++)
    if (aud_kind(K[i].codec) != K[i].kind) {
      printf("  \"%s\" WRONG\n", K[i].codec);
      bad++;
    }

  printf("the same number of tracks\n");
  check("the file's order", "en:AC3:6,fr:AC3:6*", "en:ac3:6,fr:ac3:6", "0 1");
  check("the default track first", "en:DTS:6,fr:AC3:6*,de:AC3:2", "fr:ac3:6,en:dts:6,de:ac3:2", "1 0 2");
  check("the default track first, others alike and 7.1 (#863)",
        "cs:DTS:6,cs:EAC3:6*,en:TRUEHD:8,en:EAC3:8,en:EAC3:6,en:DTS:8,en:DTS:8,en:DTS:6",
        "cs:eac3:6,cs:dts:6,en:true-hd:8,en:ac3:6,en:eac3:6,en:dts:8,en:dts:8,en:dts:6", "1 0 2 3 4 5 6 7");
  check("two alike before the default one", "en:DTS:8,en:DTS:8,cs:AC3:6*", "cs:ac3:6,en:dts:8,en:dts:8", "1 2 0");
  check("the default one is one of two alike", "cs:AC3:6,en:DTS:8,en:DTS:8*", "en:dts:8,cs:ac3:6,en:dts:8", "1 2 0");
  check("E-AC3 7.1 by its core, in the file's order", "en:EAC3:8,en:AC3:6", "en:ac3:6,en:ac3:6", "0 1");
  check("another order, nothing alike", "en:AC3:6*,fr:DTS:6,de:AAC:2", "de:aac:2,en:ac3:6,fr:dts:6", "1 2 0");
  check("another order: alike ones in the order they come", "en:DTS:8*,en:DTS:8,fr:AC3:6", "fr:ac3:6,en:dts:8,en:dts:8",
        "1 2 0");
  check("another order: a real AC3 track isn't taken for the core", "en:EAC3:8*,en:AC3:6,fr:AC3:2",
        "fr:ac3:2,en:ac3:6,en:eac3:8", "2 1 0");
  check("a track nothing matches: the positions stay", "en:OPUS:6,fr:AC3:6*", "fr:ac3:6,en:pcm:6", "0 1");
  check("AC3 is never listed as E-AC3", "en:AC3:6,fr:AC3:6*", "fr:ac3:6,en:eac3:6", "0 1");
  check("the core has no more channels than the track", "en:EAC3:2,fr:AC3:6*", "fr:ac3:6,en:ac3:6", "0 1");
  printf(bad ? "%d WRONG\n" : "all passed\n", bad);
  return bad ? 1 : 0;
}
